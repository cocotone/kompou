#include "pkg/Import.h"

#include "core/FileKind.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "core/TsText.h"
#include "core/Uuid.h"
#include "core/Xml.h"
#include "dmg/Build.h"
#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Read.h"
#include "ir/Model.h"
#include "pkg/Folders.h"
#include "pkg/Identifiers.h"
#include "pkg/Languages.h"
#include "pkg/LanguagesReader.h"
#include "pkg/Read.h"
#include "pkg/Uninstaller.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <unordered_map>
#include <utility>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

using ts::Js;

constexpr size_t kMaxItems = 1000000;             // files, links and folders of all Payloads
constexpr size_t kMaxPath = 1024;                 // PATH_MAX of macOS
constexpr size_t kMaxPathBytes = 256u << 20;      // of their paths and the targets of the links, together
constexpr uint64_t kItemCost = 1024;              // what an item counts at least, for ImportOptions::maxFiles
constexpr uint64_t kMaxPicture = 64u << 20;       // the picture of a disk image
constexpr uint64_t kMaxDsStore = 16u << 20;

/// Thrown after the error is reported.
struct Refused {};

/// An object with these members, in this order.
Js objectOf(std::vector<std::pair<std::string, Js>> members) {
    Js o = Js::object();
    for (auto& [k, v] : members) o.set(k, std::move(v));
    return o;
}

/// "/Library/Fonts" -> "/Library"; "/Library" -> "/".
std::string parentOf(const std::string& absolute) {
    auto slash = absolute.rfind('/');
    return slash == 0 || slash == std::string::npos ? "/" : absolute.substr(0, slash);
}

std::string nameOf(const std::string& absolute) { return absolute.substr(absolute.rfind('/') + 1); }

/// Whether the absolute `path` is `folder` or below it.
bool isIn(const std::string& path, const std::string& folder) {
    return startsWith(path, folder) && (path.size() == folder.size() || path[folder.size()] == '/');
}

/// The lines of a variable of a script that pkg/Uninstaller.h writes: `name='line\nline'`, with '\'' for a quote.
std::vector<std::string> shellLines(const std::string& script, const std::string& name) {
    const std::string marker = "\n" + name + "='";
    auto at = script.find(marker);
    if (at == std::string::npos) return {};
    std::string value;
    for (size_t i = at + marker.size(); i < script.size(); ++i) {
        if (script[i] != '\'') {
            value += script[i];
        } else if (script.compare(i, 4, "'\\''") == 0) {
            value += '\'';
            i += 3;
        } else {
            break;
        }
    }
    std::vector<std::string> out;
    for (auto& line : split(value, '\n'))
        if (!line.empty()) out.push_back(line);
    return out;
}

/// The string of JavaScript after `marker` in `script`, as jsString of Distribution.cpp writes it.
std::optional<std::string> jsStringAfter(const std::string& script, const std::string& marker) {
    auto at = script.find(marker);
    if (at == std::string::npos) return std::nullopt;
    size_t i = at + marker.size();
    if (i >= script.size() || script[i] != '"') return std::nullopt;
    std::string out;
    for (++i; i < script.size() && script[i] != '"'; ++i) {
        if (script[i] != '\\') {
            out += script[i];
        } else if (script.compare(i, 4, "\\x3E") == 0) {
            out += '>';
            i += 3;
        } else if (++i < script.size()) {
            out += script[i] == 'n' ? '\n' : script[i];
        }
    }
    if (i >= script.size()) return std::nullopt;
    return out;
}

/// The ids in 'quotes' in a call such as "allSelected(['a', 'b'])".
std::vector<std::string> quotedIds(const std::string& call) {
    std::vector<std::string> out;
    for (size_t i = 0; (i = call.find('\'', i)) != std::string::npos;) {
        auto end = call.find('\'', i + 1);
        if (end == std::string::npos) break;
        out.push_back(call.substr(i + 1, end - i - 1));
        i = end + 1;
    }
    return out;
}

/// A text that Installer shows, in each language of the package; one text when it has no languages.
using Texts = std::vector<std::string>;

/// A choice of the Distribution.
struct ChoiceNode {
    std::string id, selectedScript;
    Texts title, description;
    bool visible = true, enabled = true, selected = true;
    std::vector<std::string> packages;        // pkg-ref ids
    std::vector<const ChoiceNode*> children;  // from the outline
};

/// A feature as it goes into the definition.
struct FeatureDecl {
    std::string id, parent;
    Texts title, description;
    bool hidden = false;
    int level = 1;
    bool allowAbsent = true;
    std::string folder;  // "Main.pkg": the component package with its files; "" for none
};

/// An item of a Payload.
struct PayloadEntry {
    std::string path;  // absolute: "/Library/Fonts/a.ttf"
    char kind = 'f';   // f file, d folder, l link
    uint32_t mode = 0, gid = 0;
    uint64_t size = 0;
    std::string link;  // the target of a link
};

class Importer {
public:
    Importer(const ImportOptions& o, ImportReport& r, Diagnostics& d) : opt(o), rep(r), diags(d) {}

    bool run() {
        outFile = fs::absolute(fs::u8path(opt.outPath));
        outDir = outFile.parent_path();
        std::error_code ec;
        if (fs::is_symlink(outFile, ec)) {  // also one that leads nowhere, which exists() does not see
            diags.error("KOMPOU8004", outFile.u8string(), "the definition would be written through a link",
                        "Delete the link, or choose another file with -o.");
            return false;
        }
        if (fs::exists(outFile, ec) && !opt.force) {
            diags.error("KOMPOU8002", outFile.u8string(), "the file already exists",
                        "Pass --force to overwrite it, or choose another file with -o.");
            return false;
        }
        sourcePath = fs::absolute(fs::u8path(opt.packagePath));
        try {
            if (auto size = fs::file_size(sourcePath, ec); !ec)
                budget = opt.maxGrowth && size > (UINT64_MAX - opt.maxFiles) / opt.maxGrowth ? UINT64_MAX : opt.maxFiles + size * opt.maxGrowth;
            readArchives();
            distribution = xml::parse(main.distribution);
            readLanguages();
            product();
            choices();
            features();
            scripts();
            uninstallerSettings();
            folders();
            payloads();
            components();
            definition();
            // Nothing is written before this line, but in the temporary folder.
            writeOutputs();
            writePayloads();
            makeLinks();
            writeDefinition();
        } catch (const Refused&) {
            return false;
        } catch (const std::exception& e) {
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot read the package: ") + e.what(),
                        "Give the path of an installer package (.pkg) or disk image (.dmg) that Kompou built. If it is one, the file\n"
                        "is damaged.");
            return false;
        }
        return true;
    }

private:
    // ------------------------------------------------------------------ the archives

    void readArchives() {
        std::string packagePath = sourcePath.u8string(), uninstallerPath;
        rep.diskImage = fileKind(packagePath) == FileKind::Dmg;
        if (rep.diskImage) {
            openDiskImage(packagePath, uninstallerPath);
        } else if (!opt.uninstallerPath.empty()) {
            uninstallerPath = fs::absolute(fs::u8path(opt.uninstallerPath)).u8string();
            uninstallerShown = opt.uninstallerPath;
        } else {
            const auto beside = fs::u8path("Uninstall " + sourcePath.filename().u8string());
            uninstallerShown = (fs::u8path(opt.packagePath).parent_path() / beside).u8string();
            // A link beside the package can have come with it.
            std::error_code ec;
            if (fs::is_regular_file(fs::symlink_status(sourcePath.parent_path() / beside, ec)))
                uninstallerPath = (sourcePath.parent_path() / beside).u8string();
        }
        main = readPackage(rep.diskImage ? mainPackage : packagePath);
        checkOrigin();
        if (uninstallerPath.empty()) return;
        try {
            uninstaller = readPackage(uninstallerPath);
            uninstallerInfo = xml::parse(uninstaller.distribution);
            auto* id = uninstallerInfo.child("product");
            if (generatorOf(uninstaller).empty() || !id || id->attributeOr("id") != productId(main) + ".uninstaller")
                throw std::runtime_error("it is not the uninstaller of " + productId(main));
            hasUninstaller = true;
            rep.uninstaller = uninstallerShown;
        } catch (const std::exception& e) {
            badUninstaller = true;
            diags.warning("KOMPOU8007", uninstallerShown, std::string("cannot read the uninstaller: ") + e.what(),
                          "The definition gets the uninstaller that Kompou writes by default.");
        }
    }

    /// Reads the volume of a disk image: the packages go into the work folder, macos.dmg into `finder` and `picture`.
    void openDiskImage(const std::string& path, std::string& uninstallerPath) {
        std::optional<dmg::ImageReader> image;
        dmg::Volume volume;
        try {
            image.emplace(path);
            volume = dmg::readHfs(*image);
        } catch (const std::exception& e) {
            const bool apfs = std::string(e.what()).find("APFS") != std::string::npos;
            diags.error("KOMPOU8010", opt.packagePath, std::string("cannot read the disk image: ") + e.what(),
                        apfs ? "Kompou reads disk images of one Mac OS Extended volume, as it writes them. Copy the .pkg out of\n"
                               "the image and import the .pkg."
                             : "Kompou reads disk images of one Mac OS Extended volume, compressed with zlib (UDZO), as it writes them.\n"
                               "Convert another one with `hdiutil convert <image> -format UDZO -o <new image>`, or copy the .pkg out\n"
                               "of it and import the .pkg.");
            throw Refused();
        }
        volumeName = volume.name;
        const dmg::VolumeFile *package = nullptr, *remover = nullptr, *back = nullptr;
        bool app = false;
        const std::string pictures = ".background/";
        for (auto& f : volume.files) {
            const bool top = f.path.find('/') == std::string::npos;
            const std::string name = toLowerAscii(f.path);
            app = app || (top && endsWith(name, ".app"));
            if (f.directory || f.link) continue;
            if (top && endsWith(name, ".pkg") && !startsWith(f.path, "Uninstall ") && !package) package = &f;
            if (startsWith(f.path, pictures) && f.path.find('/', pictures.size()) == std::string::npos) back = &f;
            if (f.path == ".DS_Store") {
                try {
                    finder = dmg::readDsStore(readSmall(*image, volume, f, kMaxDsStore));
                } catch (const std::exception& e) {
                    note(std::string("the .DS_Store of the disk image cannot be read (") + e.what() +
                         "): macos.dmg.window and iconSize are left to their defaults");
                }
            }
        }
        if (!package) {
            diags.error("KOMPOU8006", opt.packagePath,
                        app ? "the disk image holds an application to drag into a folder, not an installer package"
                            : "the disk image holds no installer package (.pkg)",
                        app ? "Kompou's disk images carry a .pkg. Define a package that installs the application into\n"
                              "MacApplicationsFolder, and build it with --target dmg."
                            : "Import a disk image that Kompou built (--target dmg).");
            throw Refused();
        }
        for (auto& f : volume.files)
            if (f.path == "Uninstall " + package->path && !f.directory && !f.link) remover = &f;
        packageNameOnVolume = package->path;
        work.emplace("import");
        mainPackage = (work->path / "package.pkg").u8string();
        copyOut(*image, volume, *package, mainPackage);
        if (remover) {
            uninstallerPath = (work->path / "uninstaller.pkg").u8string();
            uninstallerShown = remover->path + " on the volume";
            copyOut(*image, volume, *remover, uninstallerPath);
        }
        if (back) {
            pictureName = back->path.substr(pictures.size());
            picture = readSmall(*image, volume, *back, kMaxPicture);
        }
    }

    static std::string readSmall(dmg::ImageReader& image, const dmg::Volume& volume, const dmg::VolumeFile& f, uint64_t limit) {
        if (f.size > limit) throw std::runtime_error(f.path + " on the volume is too large");
        std::string bytes;
        dmg::readFile(image, volume, f, [&](const char* p, size_t n) { bytes.append(p, n); });
        return bytes;
    }

    void copyOut(dmg::ImageReader& image, const dmg::Volume& volume, const dmg::VolumeFile& f, const std::string& to) {
        if (f.size > budget) tooLarge();
        std::ofstream out(fs::u8path(to), std::ios::binary | std::ios::trunc);
        dmg::readFile(image, volume, f, [&](const char* p, size_t n) {
            if (!out.write(p, std::streamsize(n))) throw std::runtime_error("cannot write to the temporary folder");
        });
        out.close();
        if (!out) throw std::runtime_error("cannot write to the temporary folder");
    }

    [[noreturn]] void tooLarge() {
        throw std::runtime_error("its files would take more than " + std::to_string(budget >> 20) + " MB, far more than the package itself");
    }

    /// The version of the Kompou that built every component package, or "".
    static std::string generatorOf(const PackageArchive& p) {
        const std::string kompou = "Kompou ";
        std::string version;
        if (!p.productArchive) return {};
        for (auto& c : p.components) {
            const auto generator = xml::parse(c.packageInfo).attributeOr("generator-version");
            if (!startsWith(generator, kompou)) return {};
            version = generator.substr(kompou.size());
        }
        return version;
    }

    static std::string productId(const PackageArchive& p) {
        auto root = xml::parse(p.distribution);
        auto* product = root.child("product");
        return product ? product->attributeOr("id") : std::string();
    }

    void checkOrigin() {
        generatorVersion = generatorOf(main);
        if (generatorVersion.empty()) {
            diags.error("KOMPOU8005", opt.packagePath, "the package was not built by Kompou",
                        "kompou import reads the .pkg and .dmg files that Kompou builds. For a package of another tool, write the\n"
                        "definition by hand (docs/macos.md), with the folders and files of the package.");
            throw Refused();
        }
        if (endsWith(productId(main), ".uninstaller") && main.components.size() == 1 && main.components[0].name == "uninstaller.pkg") {
            diags.error("KOMPOU8008", opt.packagePath, "this is the uninstaller of a product, not its installer package",
                        "Import the installer package; the uninstaller next to it is read with it.");
            throw Refused();
        }
    }

    static const ComponentFolder* folderNamed(const PackageArchive& p, const std::string& folder) {
        for (auto& c : p.components)
            if (c.name == folder) return &c;
        return nullptr;
    }

    /// The text of the script `file` ("./postinstall") in the Scripts of a component package; "" when there is none.
    static std::string scriptOf(const PackageArchive& p, const std::string& folder, const std::string& file) {
        auto* c = folderNamed(p, folder);
        if (!c || !c->scripts) return {};
        for (auto& f : readArchivedFiles(p.xar, *c->scripts))
            if (f.entry.path == file && f.entry.isFile()) return f.data;
        return {};
    }

    // ------------------------------------------------------------------ the Distribution

    /// The languages of a package with several, the first culture of its build first.
    void readLanguages() {
        const std::string file = ".lproj/Localizable.strings";
        std::vector<std::string> found;
        for (auto& [path, data] : main.resources) {
            if (!endsWith(path, file)) continue;
            found.push_back(path.substr(0, path.size() - file.size()));
            languages.push_back({found.back(), {}, readStringsFile(data)});
        }
        const auto cultures = culturesOf(found);
        for (size_t i = 0; i < languages.size(); ++i) languages[i].culture = cultures[i];
    }

    /// A text of the Distribution: in a package with several languages it is the key of the texts.
    Texts shown(const std::string& text) const {
        if (languages.empty()) return {text};
        Texts out;
        for (auto& l : languages) {
            auto it = l.texts.find(text);
            out.push_back(it == l.texts.end() ? text : it->second);
        }
        return out;
    }

    void product() {
        auto* t = distribution.child("title");
        names = shown(t ? t->text : std::string());
        name = names[0];
        auto* prod = distribution.child("product");
        if (!prod) throw std::runtime_error("the Distribution has no <product>");
        identifier = prod->attributeOr("id");
        version = prod->attributeOr("version");
        if (identifier.empty()) throw std::runtime_error("the Distribution has no product id");
        if (auto* o = distribution.child("options")) hostArchitectures = o->attributeOr("hostArchitectures");
        if (auto* d = distribution.child("domains")) {
            const bool system = d->attributeOr("enable_localSystem") == "true", home = d->attributeOr("enable_currentUserHome") == "true";
            scope = system && home ? "perUserOrMachine" : home ? "perUser" : "";
        }
        if (auto* v = distribution.child("volume-check"))
            if (auto* a = v->child("allowed-os-versions"))
                if (auto* os = a->child("os-version")) minimumSystemVersion = os->attributeOr("min");
        for (auto& e : distribution.children)
            if (auto ref = xml::trimmed(e.text); e.name == "pkg-ref" && !ref.empty()) {
                if (ref[0] == '#') ref = ref.substr(1);
                if (!packageFiles.emplace(e.attributeOr("id"), ref).second) throw std::runtime_error("the Distribution has a package twice");
            }
        if (auto* s = distribution.child("script")) script = s->text;
        for (auto& c : main.components)
            if (xml::parse(c.packageInfo).attributeOr("install-location", "/") != "/")
                throw std::runtime_error(c.name + " is not installed to /, as the packages of Kompou are");
        rep.time = parseIsoTime(main.xar.creationTime).value_or(0);
    }

    void choices() {
        for (auto& e : distribution.children) {
            if (e.name != "choice") continue;
            ChoiceNode c;
            c.id = e.attributeOr("id");
            c.title = shown(e.attributeOr("title"));
            c.description = shown(e.attributeOr("description"));
            c.visible = e.attributeOr("start_visible", "true") != "false";
            c.enabled = e.attributeOr("start_enabled", "true") != "false";
            c.selected = e.attributeOr("start_selected", "true").find("true") != std::string::npos;  // or startSelected(true)
            c.selectedScript = e.attributeOr("selected");
            for (auto* ref : e.all("pkg-ref")) c.packages.push_back(ref->attributeOr("id"));
            if (!choiceById.emplace(c.id, c).second) throw std::runtime_error("the Distribution has a choice twice");
        }
        std::set<std::string> placed;
        std::function<void(const xml::Node&, std::vector<const ChoiceNode*>&)> lines = [&](const xml::Node& n, std::vector<const ChoiceNode*>& out) {
            for (auto* line : n.all("line")) {
                auto it = choiceById.find(line->attributeOr("choice"));
                if (it == choiceById.end()) throw std::runtime_error("the outline names a choice that is not there");
                if (!placed.insert(it->first).second) throw std::runtime_error("the outline has a choice twice");  // or in itself
                out.push_back(&it->second);
                lines(*line, it->second.children);
            }
        };
        auto* outline = distribution.child("choices-outline");
        if (!outline) throw std::runtime_error("the Distribution has no choices-outline");
        lines(*outline, outlineTop);
    }

    /// Notes the package of a feature when its identifier is not the one that it has by default.
    void identifierOf(const std::string& feature, const std::string& package) {
        ir::MacPkg defaults;
        defaults.identifier = identifier;
        if (package != packageIdentifier(defaults, feature)) packageIdentifiers.set(feature, Js::text(package));
    }

    /// The folder in the archive of the first package of `c`, which no other choice may install; "" when it has none.
    std::string packageOf(const ChoiceNode& c) {
        if (c.packages.empty()) return {};
        auto it = packageFiles.find(c.packages[0]);
        if (it == packageFiles.end() || !folderNamed(main, it->second)) throw std::runtime_error("no package for " + c.packages[0]);
        if (c.packages.size() > 1 || !installed.insert(it->second).second)
            throw std::runtime_error("the choices do not have one package each, as Kompou writes them");
        return it->second;
    }

    void features() {
        const std::string prefix = identifier + ".";
        std::set<std::string> ids;  // in lower case, as in the package
        std::function<void(const ChoiceNode&, const std::string&)> feature = [&](const ChoiceNode& c, const std::string& parent) {
            FeatureDecl f;
            f.parent = parent;
            std::vector<const ChoiceNode*> children = c.children;
            const ChoiceNode* files = &c;
            if (!children.empty() && children[0]->id == c.id + "$files") {
                files = children[0];
                children.erase(children.begin());
            }
            f.folder = packageOf(*files);
            const std::string suffix = startsWith(c.id, prefix) ? c.id.substr(prefix.size()) : c.id;
            if (endsWith(f.folder, ".pkg")) f.id = f.folder.substr(0, f.folder.size() - 4);
            else f.id = toLowerAscii(c.title[0]) == suffix ? c.title[0] : suffix;  // a feature without files: its title is its id by default
            if (!isMsiIdentifier(f.id)) throw std::runtime_error("'" + f.id + "' is not the id of a feature");
            if (!ids.insert(toLowerAscii(f.id)).second) throw std::runtime_error("the feature " + f.id + " is there twice");
            if (toLowerAscii(f.id) != suffix) note("the choice " + c.id + " does not match the feature id '" + f.id + "' as Kompou names it");
            f.title = c.title;
            f.description = c.description;
            f.hidden = !c.visible;
            if (c.selected && !c.enabled) f.allowAbsent = false;
            else if (!c.selected) f.level = c.enabled ? 2 : 0;
            if (auto* p = f.folder.empty() ? nullptr : folderNamed(main, f.folder); p && p->scripts)
                note("left out: the scripts of the package " + f.folder);
            if (!f.folder.empty()) identifierOf(f.id, files->packages[0]);
            featureByChoice[c.id] = f.id;
            featureList.push_back(f);
            for (auto* child : children) feature(*child, featureByChoice[c.id]);
        };
        for (auto* c : outlineTop) {
            if (c->id == prefix + "preinstall" || c->id == prefix + "postinstall") {
                auto it = c->packages.empty() ? packageFiles.end() : packageFiles.find(c->packages[0]);
                auto* p = it == packageFiles.end() ? nullptr : folderNamed(main, it->second);
                if (p && !p->payload) {  // else a feature with this name
                    (c->id == prefix + "preinstall" ? preinstallFolder : postinstallFolder) = packageOf(*c);
                    continue;
                }
            }
            if (startsWith(c->id, prefix + "leftout$")) {  // made from the features
                packageOf(*c);
                continue;
            }
            if (startsWith(c->id, prefix + "previous$")) {
                previous.emplace_back(c, packageOf(*c));
                continue;
            }
            feature(*c, "");
        }
        rep.features = featureList.size();
        for (auto& c : main.components)
            if (!installed.count(c.name)) note("left out: the package " + c.name + ", which no choice installs");
    }

    // ------------------------------------------------------------------ scripts, uninstaller, folders

    void scripts() {
        if (!preinstallFolder.empty()) addOutput("macos/preinstall", scriptOf(main, preinstallFolder, "./preinstall"), true);
        if (!postinstallFolder.empty()) addOutput("macos/postinstall", scriptOf(main, postinstallFolder, "./postinstall"), true);
        // The folders that the scripts keep: they tell the folders that macos.pkg.installLocations moved.
        for (auto& c : main.components) {
            const bool removes = endsWith(c.name, "-previous.pkg"), leftOut = endsWith(c.name, "-leftout.pkg");
            if (!removes && !leftOut) continue;
            sharedFrom(scriptOf(main, c.name, removes ? "./postinstall" : "./preinstall"));
            break;
        }
        // The message about a newer release (majorUpgrade).
        for (auto* marker : {"my.result.message = ", "my.result.message = system.localizedString("})
            if (auto message = jsStringAfter(script, marker)) newerMessage = shown(*message);
    }

    void sharedFrom(const std::string& text) {
        if (text.empty()) return;
        shared = shellLines(text, "shared");
        haveShared = true;
    }

    void uninstallerSettings() {
        if (!hasUninstaller) return;
        auto* t = uninstallerInfo.child("title");
        const std::string title = t ? t->text : std::string();
        if (title == name + " (アンインストール)") japanese = true;
        else if (title != name + " (Uninstall)") note("the uninstaller has the title '" + title + "', which Kompou does not write for " + name);
        sharedFrom(scriptOf(uninstaller, "uninstaller.pkg", "./postinstall"));
        const auto hook = scriptOf(uninstaller, "uninstaller.pkg", "./uninstall");
        if (hook.empty()) return;
        addOutput("macos/uninstall", hook, true);
        hasUninstallHook = true;
    }

    /// The folders of macOS, with the paths that macos.pkg.installLocations gave them.
    void folders() {
        for (auto& f : macFolders()) folderPath[f.id] = f.path;
        if (!haveShared) return;
        std::set<std::string> standard, extra;
        for (auto& s : sharedFolders({})) standard.insert(s);
        for (auto& s : shared) {
            if (standard.count(s)) continue;
            if (!isPathBelow(s, false)) throw std::runtime_error("a script has a bad folder: " + s);
            extra.insert("/" + s + "/");  // with "/" at the end, what is below a folder follows it
        }
        // The deepest ones: installLocations adds the folders above a path too.
        for (auto it = extra.begin(); it != extra.end(); ++it) {
            auto next = std::next(it);
            if (next == extra.end() || !startsWith(*next, *it)) addMoved(it->substr(0, it->size() - 1));
        }
    }

    void addMoved(const std::string& path) {
        moved.push_back(path);
        if (moved.size() > macFolders().size()) throw std::runtime_error("no folder of macOS is left for " + path);
    }

    /// Gives each moved folder (from the scripts, or a folder of a Payload under no folder of macOS) a MacFolder id.
    void assignMoved(const std::set<std::string>& used) {
        std::set<std::string> taken;
        for (auto& path : moved) {
            auto free = [&](const MacFolder& f) {
                if (taken.count(f.id) || (!scope.empty() && f.systemOnly)) return false;
                return std::none_of(used.begin(), used.end(), [&](auto& u) { return isIn(u, f.path) && !isIn(u, path); });
            };
            const MacFolder* pick = nullptr;
            for (auto& f : macFolders())
                if (!pick && nameOf(f.path) == nameOf(path) && free(f)) pick = &f;
            for (auto& f : macFolders())
                if (!pick && free(f)) pick = &f;
            if (!pick) throw std::runtime_error("no folder of macOS is left for " + path);
            taken.insert(pick->id);
            folderPath[pick->id] = path;
            installLocations.push_back({pick->id, path});
        }
        if (installLocations.empty()) return;
        std::string list;
        for (auto& [id, path] : installLocations) list += (list.empty() ? "" : ", ") + id + ": " + path;
        note("macos.pkg.installLocations: the ids of the folders were chosen (" + list + "); any id gives the same package");
    }

    // ------------------------------------------------------------------ the Payloads

    static std::string payloadPath(const std::string& feature, const std::string& path) { return "files/" + feature + path; }

    /// Reads and checks every Payload; writePayloads() writes the files.
    void payloads() {
        std::set<std::string> used;  // the folders that have files or links
        size_t items = 0, bytes = 0;
        uint64_t left = budget;
        for (auto& f : featureList) {
            if (f.folder.empty()) continue;
            auto* c = folderNamed(main, f.folder);
            if (!c->payload) throw std::runtime_error(f.folder + " has no Payload");
            auto& entries = payload[f.id];
            std::set<std::string> seen;
            auto bad = [&](const char* what, const std::string& path) { return std::runtime_error(std::string(what) + " in " + f.folder + ": " + path); };
            readArchived(
                main.xar, *c->payload,
                [&](const CpioEntry& e) {
                    PayloadEntry x;
                    x.kind = e.isDirectory() ? 'd' : e.isLink() ? 'l' : e.isFile() ? 'f' : 'o';
                    if (x.kind == 'o') throw bad("a special file", e.path);
                    if (e.path == "." && x.kind == 'd') x.path = "/";
                    else if (startsWith(e.path, "./") && isPathBelow(std::string_view(e.path).substr(2), false)) x.path = e.path.substr(1);
                    else throw bad("a bad path", e.path);
                    if (!seen.insert(x.path).second) throw bad("an item that is there twice", e.path);
                    if (e.path.size() > kMaxPath || (x.kind == 'l' && e.size > kMaxPath)) throw bad("a path that is too long", e.path);
                    x.mode = e.mode & 07777;
                    x.gid = e.gid;
                    x.size = e.size;
                    bytes += x.path.size() + (x.kind == 'l' ? size_t(e.size) : 0);
                    if (++items > kMaxItems || bytes > kMaxPathBytes) throw std::runtime_error("the package has too many files");
                    if (left < kItemCost || left - kItemCost < e.size) tooLarge();
                    left -= kItemCost + e.size;
                    if (x.kind != 'd') {
                        used.insert(parentOf(x.path));
                        ++rep.files;
                    }
                    entries.push_back(std::move(x));
                },
                [&](const char* p, size_t n) {
                    if (entries.back().kind == 'l') entries.back().link.append(p, n);
                },
                [] {});
            std::set<std::string> folders{"/"};  // those above the items
            for (auto& e : entries)
                for (auto above = parentOf(e.path); folders.insert(above).second;) above = parentOf(above);
            for (auto& e : entries) {
                if (e.kind != 'd' && folders.count(e.path)) throw bad("an item below a file or link", e.path);
                if (e.kind == 'l' && !leadsInside(e))
                    throw bad("a symbolic link that leads out of the package", e.path + " -> " + e.link);
                if (e.kind != 'd') checkPath(payloadPath(f.id, e.path), e.kind == 'l');
            }
        }
        // Folders of a Payload under no folder of macOS: macos.pkg.installLocations moved one there, and nothing said where.
        bool guessed = false;
        for (auto& u : used) {
            if (std::any_of(moved.begin(), moved.end(), [&](auto& m) { return isIn(u, m); })) continue;
            if (std::any_of(macFolders().begin(), macFolders().end(), [&](auto& f) { return isIn(u, f.path); })) continue;
            if (u == "/") throw std::runtime_error("a file at the root of the disk");
            addMoved("/" + split(u.substr(1), '/')[0]);
            guessed = true;
        }
        if (guessed)
            note("some files are under no folder of macOS: a folder moved there with macos.pkg.installLocations was guessed; the "
                 "uninstaller of the definition may keep other folders than the original one");
        assignMoved(used);
    }

    /// Whether the target of a link stays below the root of the Payload. Kompou packs no others (KOMPOU1711).
    static bool leadsInside(const PayloadEntry& e) {
        if (e.link.empty() || e.link[0] == '/' || e.link.find('\0') != std::string::npos) return false;
        if (kWindows && e.link.find_first_of("\\:") != std::string::npos) return false;
        size_t depth = size_t(std::count(e.path.begin(), e.path.end(), '/')) - 1;  // of the folder of the link
        for (auto& part : split(e.link, '/')) {
            if (part.empty() || part == ".") continue;
            if (part != "..") ++depth;
            else if (depth-- == 0) return false;
        }
        return true;
    }

    // ------------------------------------------------------------------ directories and components

    /// The directory id of an absolute folder path, made with the folders above it when needed.
    std::string directoryOf(const std::string& path) {
        if (auto it = dirIds.find(path); it != dirIds.end()) return it->second;
        if (path == "/Applications" && ownApplications) {
            const std::string id = uniqueDir("Applications");
            directories.push_back({id, "MacApplicationsFolder", "."});
            return dirIds[path] = id;
        }
        // The folder of macOS that it is, or the deepest one above it.
        std::string best, bestPath;
        for (auto& [id, p] : folderPath) {
            if (path == p) return dirIds[path] = id;
            if (isIn(path, p) && p.size() > bestPath.size()) best = id, bestPath = p;
        }
        if (best.empty()) throw std::runtime_error("no folder of macOS holds " + path);
        const std::string above = parentOf(path);
        const std::string parent = above == bestPath ? best : directoryOf(above);
        const std::string id = uniqueDir(nameOf(path), parent);
        directories.push_back({id, parent, nameOf(path)});
        return dirIds[path] = id;
    }

    std::string uniqueDir(const std::string& dirName, const std::string& parent = {}) {
        std::string base = toMsiIdentifier(dirName);
        if (base.size() > 60) base.resize(60);
        std::string id = base;
        auto taken = [&](const std::string& s) { return dirNames.count(s) || findMacFolder(s); };
        if (auto above = dirNames.find(parent); taken(id) && above != dirNames.end()) {
            const std::string qualified = toMsiIdentifier(above->second + "_" + dirName);
            if (qualified.size() <= 60) id = qualified;
        }
        while (taken(id)) id = base + "_" + std::to_string(++lastNumber[base] + 1);
        dirNames[id] = dirName;
        return id;
    }

    void components() {
        for (auto& [feature, entries] : payload)
            for (auto& e : entries)
                if (e.path == "/Applications" && e.kind == 'd' && e.mode == 0755 && e.gid == 0) ownApplications = true;
        std::set<std::string> ids;
        for (auto& f : featureList) {
            auto it = payload.find(f.id);
            if (it == payload.end()) continue;
            // The files by folder; folders with nothing in them.
            std::map<std::string, std::vector<const PayloadEntry*>> byFolder;
            std::vector<std::string> order;
            std::set<std::string> parents;
            for (auto& e : it->second)
                if (e.path != "/") parents.insert(parentOf(e.path));
            for (auto& e : it->second) {
                if (e.kind == 'd' && (parents.count(e.path) || e.path == "/")) continue;  // made for what is in it
                const std::string folder = e.kind == 'd' ? e.path : parentOf(e.path);
                auto [list, added] = byFolder.try_emplace(folder);
                if (added) order.push_back(folder);
                if (e.kind != 'd') list->second.push_back(&e);
            }
            for (auto& folder : order) {
                const std::string dir = directoryOf(folder);
                std::string id = dir;
                if (ids.count(id)) id = toMsiIdentifier(f.id + "_" + dir);
                while (id.size() > 72 || ids.count(id)) id = toMsiIdentifier(f.id).substr(0, 60) + "_" + std::to_string(++lastComponent);
                ids.insert(id);
                Js c = Js::object();
                c.set("directory", Js::text(dir));
                c.set("feature", Js::text(f.id));
                if (auto& list = byFolder[folder]; !list.empty()) {
                    Js files = Js::array(true);
                    for (auto* e : list) files.push(objectOf({{"source", Js::text(payloadPath(f.id, e->path))}}));
                    c.set("files", files);
                    c.multiline = true;
                }
                jComponents.set(id, c);
                ++rep.components;
            }
        }
        rep.directories = directories.size();
    }

    // ------------------------------------------------------------------ the definition

    void note(const std::string& n) {
        if (noted.insert(n).second) rep.notes.push_back(n);
    }

    /// A text of the definition; loc(`id`) when it differs between the languages.
    Js localized(const Texts& texts, const std::string& id) {
        if (std::all_of(texts.begin(), texts.end(), [&](auto& t) { return t == texts[0]; })) return Js::text(texts[0]);
        strings.emplace_back(id, texts);
        Js loc;
        loc.raw = "loc(" + ts::q(id) + ")";
        return loc;
    }

    /// Adds the page or picture of `element` to the outputs, and returns its path in macos/, or an empty value; when each
    /// language has one of its own, loc(`id`) with their paths in macos/<language>/. An .rtfd page is a folder.
    Js page(const char* element, const std::string& key, const std::string& id) {
        auto* e = distribution.child(element);
        if (!e) return {};
        const std::string file = e->attributeOr("file");
        auto add = [&](const std::string& from, const std::string& to) {
            bool found = false;
            for (auto& [path, data] : main.resources) {
                if (path != from && !startsWith(path, from + "/")) continue;
                addOutput(to + path.substr(from.size()), data);
                found = true;
            }
            return found;
        };
        if (!file.empty()) {
            if (add(file, "macos/" + file)) return Js::text("macos/" + file);
            Texts paths;
            for (auto& l : languages)
                if (const auto to = "macos/" + l.name + "/" + file; add(l.name + ".lproj/" + file, to)) paths.push_back(to);
            if (!paths.empty() && paths.size() == languages.size()) return localized(paths, id);
        }
        note("left out: macos.pkg." + key + ", whose file is not in the package" + (languages.empty() ? "" : " in every language") +
             ": Resources/" + file);
        return {};
    }

    void definition() {
        root = Js::object(true);
        Js prod = Js::object(true);
        prod.set("name", localized(names, "ProductName"));
        const auto parts = split(identifier, '.');
        prod.set("manufacturer", Js::text(parts.size() > 1 ? parts[1] : identifier), "Not in a .pkg: change it to the name of the company.");
        prod.set("version", Js::text(version));
        prod.set("upgradeCode", Js::text(formatGuid(uuidV5(kKompouNamespace, "kompou import upgradeCode " + identifier))),
                 "Not in a .pkg: made from the identifier. Use the UpgradeCode of the product's .msi when it has one.");
        if (!scope.empty()) prod.set("scope", Js::text(scope));
        if (japanese && languages.empty()) prod.set("language", Js::number(1041), "The uninstaller speaks Japanese.");
        root.set("product", prod);
        note("product.manufacturer and product.upgradeCode are not in a .pkg: the definition has made-up values");

        const bool receipts = std::any_of(featureList.begin(), featureList.end(), [](auto& f) { return !f.folder.empty(); });
        if (!newerMessage.empty()) {
            Texts standard;
            for (auto& n : names) standard.push_back("A newer version of " + n + " is already installed.");
            if (newerMessage != standard)
                root.set("majorUpgrade", objectOf({{"downgradeErrorMessage", localized(newerMessage, "NewerVersion")}}));
        } else if (receipts) {
            root.set("majorUpgrade", objectOf({{"allowDowngrades", Js::boolean(true)}}),
                     "The package does not check for a newer release on the Mac.");
        }

        Js jDirs = Js::object(true);
        for (auto& d : directories) jDirs.set(d.id, objectOf({{"parent", Js::text(d.parent)}, {"name", Js::text(d.name)}}));
        if (!jDirs.empty()) root.set("directories", jDirs);

        Js jFeatures = Js::object(true);
        for (auto& f : featureList) {
            Js x = Js::object();
            if (!f.parent.empty()) x.set("parent", Js::text(f.parent));
            if (f.title != Texts(f.title.size(), f.id)) x.set("title", localized(f.title, f.id + "Title"));
            if (f.description != Texts(f.description.size())) x.set("description", localized(f.description, f.id + "Description"));
            if (f.level != 1) x.set("level", Js::number(f.level));
            if (!f.allowAbsent) x.set("allowAbsent", Js::boolean(false));
            if (f.hidden) x.set("display", Js::text("hidden"));
            jFeatures.set(f.id, x);
        }
        root.set("features", jFeatures);
        if (!jComponents.empty()) {
            root.set("components", jComponents, "One component per folder of a feature: a .pkg has no components, and they do not change it.");
            note("the components are one per folder of a feature: a .pkg has none");
        }
        Js mac = Js::object(true);
        mac.set("pkg", macosPkg(receipts));
        if (rep.diskImage)
            if (Js d = macosDmg(); !d.empty()) mac.set("dmg", d);
        root.set("macos", mac);
        for (size_t i = 0; i < languages.size() && !strings.empty(); ++i) {
            const auto& culture = languages[i].culture;
            std::string text = "{\n  \"culture\": " + jsonQuote(culture) + ",\n  \"strings\": {";
            for (size_t n = 0; n < strings.size(); ++n)
                text += (n ? ",\n    " : "\n    ") + jsonQuote(strings[n].first) + ": " + jsonQuote(strings[n].second[i]);
            addOutput("strings/" + culture + ".json", text + "\n  }\n}\n");
        }
        if (main.xar.signature) note("the package was signed: build with --signing to sign the rebuilt one (docs/signing.md)");
        if (generatorVersion != KOMPOU_VERSION)
            note("built by Kompou " + generatorVersion + ": a rebuild by this Kompou (" + std::string(KOMPOU_VERSION) +
                 ") differs in generator-version and in what the versions changed");
    }

    Js macosPkg(bool receipts) {
        Js pkg = Js::object(true);
        pkg.set("identifier", Js::text(identifier));
        if (!hostArchitectures.empty() && hostArchitectures != "arm64,x86_64") {
            Js arch = Js::array();
            for (auto& a : split(hostArchitectures, ',')) arch.push(Js::text(a));
            pkg.set("hostArchitectures", arch);
        }
        if (!minimumSystemVersion.empty()) pkg.set("minimumSystemVersion", Js::text(minimumSystemVersion));
        if (!languages.empty()) {
            Js cultures = Js::array();
            std::string from, to;
            for (auto& l : languages) {
                cultures.push(Js::text(l.culture));
                if (l.name == l.culture) continue;
                from += (from.empty() ? "" : ", ") + l.name;
                to += (to.empty() ? "" : ", ") + l.culture;
            }
            pkg.set("cultures", cultures);
            if (!to.empty()) note("a .pkg has languages without a region (" + from + "): macos.pkg.cultures and strings/ have " + to);
        }
        for (auto& [element, id] : {std::pair{"welcome", "Welcome"}, {"readme", "Readme"}, {"license", "License"}, {"conclusion", "Conclusion"}})
            if (Js value = page(element, element, id); !value.empty()) pkg.set(element, value);
        if (Js light = page("background", "background", "Background"); !light.empty()) {
            // The dark picture and the placement, where they are not the defaults (ir::MacPkg), need the long form.
            const ir::MacPkg defaults;
            auto* e = distribution.child("background");
            const auto alignment = e->attributeOr("alignment", defaults.backgroundAlignment);
            const auto scaling = e->attributeOr("scaling", defaults.backgroundScaling);
            Js background = objectOf({{"file", light}});
            if (Js dark = page("background-darkAqua", "background.dark", "BackgroundDark"); !dark.empty()) background.set("dark", dark);
            if (alignment != defaults.backgroundAlignment) background.set("alignment", Js::text(alignment));
            if (scaling != defaults.backgroundScaling) background.set("scaling", Js::text(scaling));
            pkg.set("background", background.members.size() > 1 ? background : light);
        }
        if (!preinstallFolder.empty()) pkg.set("preinstall", Js::text("macos/preinstall"));
        if (!postinstallFolder.empty()) pkg.set("postinstall", Js::text("macos/postinstall"));
        if (!installLocations.empty()) {
            Js locations = Js::object();
            for (auto& [id, path] : installLocations) locations.set(id, Js::text(path));
            pkg.set("installLocations", locations);
        }
        Js prev = Js::object();
        const std::string ending = "-previous.pkg";
        for (auto& [c, file] : previous) {
            if (!endsWith(file, ending)) continue;
            Js became = Js::array();
            if (startsWith(c->selectedScript, "allSelected("))
                for (auto id : quotedIds(c->selectedScript)) {
                    // A feature with features below it is selected by the choice of its files ("<id>$files").
                    if (endsWith(id, "$files")) id.resize(id.size() - 6);
                    if (auto it = featureByChoice.find(id); it != featureByChoice.end()) became.push(Js::text(it->second));
                }
            const auto id = file.substr(0, file.size() - ending.size());
            prev.set(id, became);
            if (const std::string& package = c->packages[0]; endsWith(package, "-previous")) identifierOf(id, package.substr(0, package.size() - 9));
        }
        if (!prev.empty()) pkg.set("previousFeatures", prev);
        if (!packageIdentifiers.empty()) pkg.set("packageIdentifiers", packageIdentifiers);
        if (hasUninstallHook) {
            pkg.set("uninstaller", objectOf({{"script", Js::text("macos/uninstall")}}));
        } else if (!hasUninstaller && receipts) {
            if (badUninstaller) {
                note("the uninstaller was not read: the definition has the default one");
            } else if (rep.diskImage) {
                pkg.set("uninstaller", Js::boolean(false), "The disk image has no uninstaller.");
            } else {
                diags.warning("KOMPOU8007", opt.packagePath, "the uninstaller was not found: " + uninstallerShown,
                              "The definition gets the uninstaller that Kompou writes by default. If the release had one with a\n"
                              "script (macos.pkg.uninstaller.script), add it; pass --uninstaller <file> to read it.");
                note("the uninstaller was not read: the definition has the default one");
            }
        }
        return pkg;
    }

    Js macosDmg() {
        Js d = Js::object();
        if (dmg::hfsName(volumeName) != dmg::hfsName(name)) d.set("volumeName", Js::text(volumeName));
        int width = 640, height = 400;  // without macos.dmg.window
        if (!pictureName.empty()) {
            // In a folder of its own: the background of the .pkg can have the same name.
            addOutput("macos/dmg/" + pictureName, picture);
            d.set("background", Js::text("macos/dmg/" + pictureName));
            auto [w, h] = dmg::pngSize(picture);
            if (w > 0) width = w;
            if (h > 0) height = h;
        }
        if (finder.width > 0 && finder.height > 0 && (finder.width != width || finder.height != height))
            d.set("window", objectOf({{"width", Js::number(finder.width)}, {"height", Js::number(finder.height)}}));
        if (finder.iconSize > 0 && finder.iconSize != 128) d.set("iconSize", Js::number(finder.iconSize));
        if (dmg::hfsName(packageNameOnVolume) != dmg::hfsName(dmg::fileNameFor(name) + ".pkg"))
            note("the package on the volume is " + packageNameOnVolume + ", not the name Kompou gives it");
        return d;
    }

    // ------------------------------------------------------------------ the output

    struct Output {
        std::string bytes;
        bool executable = false;
    };

    void addOutput(const std::string& rel, const std::string& bytes, bool executable = false) {
        checkPath(rel);
        if (!outputs.emplace(rel, Output{bytes, executable}).second) throw std::runtime_error("the package has two files for " + rel);
    }

    /// Refuses a path in the output folder, made of names of the package, that would be elsewhere, now or through a link that is
    /// there. `link`: the path itself may be a link, which is replaced.
    void checkPath(const std::string& rel, bool link = false) {
        if (!isPathBelow(rel, kWindows)) {
            diags.error("KOMPOU8004", opt.packagePath,
                        "cannot write " + rel + (isPathBelow(rel, false) ? ": Windows does not allow this name" : ": it is not a path in the output folder"),
                        isPathBelow(rel, false) ? "Import the package on macOS or Linux." : "The package is damaged, or it is not one that Kompou built.");
            throw Refused();
        }
        if (!hasLinkBelow(outDir, fs::u8path(link ? rel.substr(0, rel.rfind('/')) : rel))) return;
        diags.error("KOMPOU8004", (outDir / fs::u8path(rel)).u8string(), "cannot write " + rel + ": there is a link on the way to it",
                    "Delete the link, or choose another folder with -o.");
        throw Refused();
    }

    [[noreturn]] void cannotWrite(const std::string& rel, const std::string& why = {}) {
        diags.error("KOMPOU8004", rel, "cannot write " + (outDir / fs::u8path(rel)).u8string() + (why.empty() ? "" : ": " + why),
                    "Check the output folder.");
        throw Refused();
    }

    /// Reports two paths of the package that are one file on this disk, as "A" and "a" on most Macs.
    [[noreturn]] void sameFile(const std::string& rel, const std::string& other) {
        diags.error("KOMPOU8004", opt.packagePath, "cannot write both " + other + " and " + rel + ": they are the same file on this disk",
                    "Choose an output folder on a case-sensitive volume, or import the package on Linux.");
        throw Refused();
    }

    /// The path written before that differs from `rel` only in case or in how accents are stored, or "".
    std::string twinOf(const std::string& rel) {
        auto key = dmg::hfsName(rel);
        for (auto& c : key)
            if (c >= u'A' && c <= u'Z') c = char16_t(c - u'A' + u'a');
        auto& first = written[key];
        if (first.empty()) first = rel;
        return first == rel ? std::string() : first;
    }

    /// Opens the file `rel` of the output folder to write it.
    std::ofstream create(const std::string& rel) {
        checkPath(rel);
        const auto path = outDir / fs::u8path(rel);
        std::error_code ec;
        if (auto twin = twinOf(rel); !twin.empty() && fs::equivalent(path, outDir / fs::u8path(twin), ec)) sameFile(rel, twin);
        fs::create_directories(path.parent_path(), ec);
        std::ofstream out(path, std::ios::binary | std::ios::trunc);
        if (!out) cannotWrite(rel);
        return out;
    }

    void close(std::ofstream& out, const std::string& rel, bool executable) {
        out.close();
        if (!out) cannotWrite(rel);
        std::error_code ec;
        if (executable)
            fs::permissions(outDir / fs::u8path(rel), fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec,
                            fs::perm_options::add, ec);
    }

    void writeOutputs() {
        for (auto& [rel, file] : outputs) {
            auto out = create(rel);
            out.write(file.bytes.data(), std::streamsize(file.bytes.size()));
            close(out, rel, file.executable);
        }
    }

    void writePayloads() {
        for (auto& f : featureList) {
            if (f.folder.empty()) continue;
            const auto& entries = payload[f.id];
            size_t next = 0;
            const PayloadEntry* now = nullptr;
            std::ofstream out;
            readArchived(
                main.xar, *folderNamed(main, f.folder)->payload,
                [&](const CpioEntry& e) {
                    now = next < entries.size() ? &entries[next++] : nullptr;
                    if (!now || e.size != now->size || (e.path == "." ? "/" : e.path.substr(1)) != now->path || e.isFile() != (now->kind == 'f'))
                        throw std::runtime_error("it changed while it was read");  // what was checked is another package
                    if (now->kind == 'f') out = create(payloadPath(f.id, now->path));
                },
                [&](const char* p, size_t n) {
                    if (now->kind == 'f' && !out.write(p, std::streamsize(n))) cannotWrite(payloadPath(f.id, now->path));
                },
                [&] {
                    if (now->kind == 'f') close(out, payloadPath(f.id, now->path), (now->mode & 0111) != 0);
                });
        }
    }

    /// Makes the links, when every file is there. Windows has to know whether one leads to a folder, so there those that lead to
    /// another link wait until it is made.
    void makeLinks() {
        std::vector<std::pair<std::string, fs::path>> links, waiting;  // the path in the output folder, the target
        for (auto& f : featureList)
            for (auto& e : payload[f.id])
                if (e.kind == 'l') links.emplace_back(payloadPath(f.id, e.path), fs::u8path(e.link).make_preferred());
        for (int round = kWindows ? 8 : 0; !links.empty(); --round) {
            for (auto& [rel, target] : links) {
                std::error_code ec;
                if (round > 0 && !fs::exists((outDir / fs::u8path(rel)).parent_path() / target, ec)) waiting.emplace_back(rel, target);
                else makeLink(rel, target);
            }
            if (waiting.size() == links.size()) round = 1;  // none of them will have its target
            links = std::exchange(waiting, {});
        }
    }

    void makeLink(const std::string& rel, const fs::path& target) {
        checkPath(rel, true);
        const auto path = outDir / fs::u8path(rel);
        std::error_code ec;
        fs::create_directories(path.parent_path(), ec);
        const auto twin = twinOf(rel);
        const auto twinPath = outDir / fs::u8path(twin);
        const auto twinType = twin.empty() ? fs::file_type::not_found : fs::symlink_status(twinPath, ec).type();
        if (twinType == fs::file_type::regular && fs::equivalent(path, twinPath, ec)) sameFile(rel, twin);
        if (fs::is_symlink(fs::symlink_status(path, ec))) fs::remove(path, ec);  // of an earlier import
        if (twinType == fs::file_type::symlink && !fs::is_symlink(fs::symlink_status(twinPath, ec))) sameFile(rel, twin);
        if (fs::is_directory(path.parent_path() / target, ec)) fs::create_directory_symlink(target, path, ec);
        else fs::create_symlink(target, path, ec);
        if (!ec) return;
        if (!kWindows) cannotWrite(rel, ec.message());
        if (!linkWarned)
            diags.warning("KOMPOU8009", path.u8string(), "cannot make the symbolic link " + path.u8string() + ": " + ec.message(),
                          "Turn on the developer mode of Windows (or run as administrator) to make symbolic links, or import the\n"
                          "package on macOS or Linux. The definition does not build without them.");
        linkWarned = true;
    }

    void writeDefinition() {
        const std::string fileName = commentText(sourcePath.filename().u8string());
        const std::string target = rep.diskImage ? "dmg" : "pkg";
        std::string text = "// Imported from " + fileName + " by `kompou import` (Kompou " + KOMPOU_VERSION + ").\n"
                           "//\n"
                           "// Built again with the time of the original in the environment (SOURCE_DATE_EPOCH=" + std::to_string(rep.time) + "),\n"
                           "// it gives the same bytes, but for what is listed below:\n"
                           "//   kompou build " + commentText(outFile.filename().u8string()) + " --target " + target + " -o rebuilt." + target + "\n";
        if (!rep.notes.empty()) {
            text += "//\n// Not carried over exactly:\n";
            for (auto& n : rep.notes) text += "//   - " + commentText(n) + "\n";
        }
        text += std::string("import { defineProduct") + (strings.empty() ? "" : ", loc") +
                " } from \"kompou\";\n\nexport default defineProduct(" + ts::renderJs(root, 0, 30) + ");\n";
        std::error_code ec;
        fs::create_directories(outDir, ec);
        std::ofstream f(outFile, std::ios::binary | std::ios::trunc);
        f << text;
        f.close();
        if (f) return;
        diags.error("KOMPOU8004", outFile.u8string(), "cannot write the definition", "Check the output path.");
        throw Refused();
    }

    struct Directory {
        std::string id, parent, name;
    };

    const ImportOptions& opt;
    ImportReport& rep;
    Diagnostics& diags;
    fs::path outFile, outDir, sourcePath;
    uint64_t budget = 0;  // what the files may take (ImportOptions::maxFiles)
    std::set<std::string> noted;

    // The packages; the work folder has those of a disk image.
    std::optional<PrivateFolder> work;
    PackageArchive main, uninstaller;
    xml::Node distribution, uninstallerInfo;  // the Distribution of each
    bool hasUninstaller = false, badUninstaller = false;
    std::string mainPackage, generatorVersion, uninstallerShown;

    // The disk image.
    std::string volumeName, packageNameOnVolume, pictureName, picture;
    dmg::FinderSettings finder;

    // The product.
    std::string name, identifier, version, hostArchitectures, scope, minimumSystemVersion, script;  // the name is the first of `names`
    Texts names, newerMessage;
    std::vector<Language> languages;                     // of a package with several; else empty
    std::vector<std::pair<std::string, Texts>> strings;  // the texts of loc(), by id
    bool japanese = false, hasUninstallHook = false;
    std::map<std::string, std::string> packageFiles;  // pkg-ref id -> "Main.pkg"
    std::map<std::string, ChoiceNode> choiceById;
    std::vector<const ChoiceNode*> outlineTop;
    std::set<std::string> installed;  // the packages of the choices
    std::vector<FeatureDecl> featureList;
    std::map<std::string, std::string> featureByChoice;
    std::vector<std::pair<const ChoiceNode*, std::string>> previous;  // the choice and its package
    std::string preinstallFolder, postinstallFolder;

    // Folders.
    std::vector<std::string> shared;  // those that the scripts keep
    bool haveShared = false;
    std::map<std::string, std::string> folderPath;  // MacFolder id -> path, with installLocations
    std::vector<std::string> moved;                 // the paths of folders that installLocations moved
    std::vector<std::pair<std::string, std::string>> installLocations;
    Js packageIdentifiers = Js::object();  // feature id -> the identifier of its package, where it is not the default
    bool ownApplications = false;
    std::map<std::string, std::vector<PayloadEntry>> payload;  // feature -> its Payload
    std::map<std::string, std::string> dirIds;                 // path -> directory id
    std::unordered_map<std::string, std::string> dirNames;     // directory id -> its name
    std::unordered_map<std::string, size_t> lastNumber;        // base of a directory id -> the last number added to it
    size_t lastComponent = 0;
    std::vector<Directory> directories;
    Js jComponents = Js::object(true), root;

    // The files of the output folder, but for the Payloads.
    std::map<std::string, Output> outputs;
    std::map<std::u16string, std::string> written;  // twinOf
    bool linkWarned = false;
};

} // namespace

bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags) {
    try {
        return Importer(opt, report, diags).run() && !diags.hasErrors();
    } catch (const std::exception& e) {  // the output or temporary folder
        diags.error("KOMPOU8004", opt.outPath, e.what(), "Check the output folder.");
        return false;
    }
}

} // namespace kompou::pkg
