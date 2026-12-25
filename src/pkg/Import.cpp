#include "pkg/Import.h"

#include "core/Text.h"
#include "core/TsText.h"
#include "core/Uuid.h"
#include "core/Xml.h"
#include "dmg/Build.h"
#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Read.h"
#include "ir/Localization.h"
#include "pkg/Folders.h"
#include "pkg/Languages.h"
#include "pkg/Read.h"
#include "pkg/Uninstaller.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <random>
#include <set>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

using ts::Js;

/// An object with these members, in this order.
Js objectOf(std::vector<std::pair<std::string, Js>> members) {
    Js o = Js::object();
    for (auto& [k, v] : members) o.set(k, std::move(v));
    return o;
}

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

bool startsWith(const std::string& s, const std::string& prefix) { return s.compare(0, prefix.size(), prefix) == 0; }

bool endsWith(const std::string& s, const std::string& suffix) {
    return s.size() >= suffix.size() && s.compare(s.size() - suffix.size(), suffix.size(), suffix) == 0;
}

std::string trimmed(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

/// "/Library/Fonts" -> "/Library"; "/Library" -> "/".
std::string parentOf(const std::string& absolute) {
    auto slash = absolute.rfind('/');
    return slash == 0 || slash == std::string::npos ? "/" : absolute.substr(0, slash);
}

std::string nameOf(const std::string& absolute) { return absolute.substr(absolute.rfind('/') + 1); }

/// The value of a variable of a script that pkg/Uninstaller.h writes: `name='line\nline'`, with '\'' for a quote.
std::vector<std::string> shellLines(const std::string& script, const std::string& name) {
    std::string marker = "\n" + name + "='";
    auto at = script.find(marker);
    if (at == std::string::npos) return {};
    std::string value;
    for (size_t i = at + marker.size(); i < script.size(); ++i) {
        if (script[i] != '\'') {
            value += script[i];
            continue;
        }
        if (script.compare(i, 4, "'\\''") == 0) {
            value += '\'';
            i += 3;
            continue;
        }
        break;
    }
    std::vector<std::string> out;
    for (auto& line : split(value, '\n'))
        if (!line.empty()) out.push_back(line);
    return out;
}

/// The string literal of JavaScript after `marker` in `script`, as Distribution.cpp's jsString writes it.
std::optional<std::string> jsStringAfter(const std::string& script, const std::string& marker) {
    auto at = script.find(marker);
    if (at == std::string::npos) return std::nullopt;
    size_t i = at + marker.size();
    if (i >= script.size() || script[i] != '"') return std::nullopt;
    std::string out;
    for (++i; i < script.size(); ++i) {
        char c = script[i];
        if (c == '"') return out;
        if (c != '\\' || i + 1 >= script.size()) {
            out += c;
            continue;
        }
        char e = script[++i];
        if (e == 'n') out += '\n';
        else if (e == 'x' && i + 2 < script.size()) {
            out += char(std::stoi(script.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else out += e;
    }
    return std::nullopt;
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

bool writeBytes(const fs::path& p, const std::string& bytes, bool executable) {
    std::error_code ec;
    fs::create_directories(p.parent_path(), ec);
    {
        std::ofstream f(p, std::ios::binary | std::ios::trunc);
        f.write(bytes.data(), std::streamsize(bytes.size()));
        if (!f) return false;
    }
    if (executable)
        fs::permissions(p, fs::perms::owner_all | fs::perms::group_read | fs::perms::group_exec | fs::perms::others_read | fs::perms::others_exec,
                        ec);
    return true;
}

fs::path makeWorkFolder() {
    std::random_device rd;
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto dir = fs::temp_directory_path() / ("kompou-import-" + std::to_string(rd()));
        std::error_code ec;
        if (fs::create_directory(dir, ec)) return dir;
    }
    throw std::runtime_error("cannot make a work folder in " + fs::temp_directory_path().u8string());
}

#if defined(_WIN32)
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

/// Thrown after the error is reported: a file of the package would be written outside of the output folder.
struct Refused {};

/// A text that Installer shows, in each language of the package; one text when it has no languages.
using Texts = std::vector<std::string>;

/// A choice of the Distribution.
struct ChoiceNode {
    std::string id, selectedScript;
    Texts title, description;
    bool visible = true, enabled = true, selected = true;
    std::vector<std::string> packages;  // pkg-ref ids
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

/// An entry of a Payload.
struct PayloadEntry {
    std::string path;  // absolute: "/Library/Fonts/a.ttf"
    char kind = 'f';   // f file, d folder, l link
    uint32_t mode = 0, gid = 0;
};

class Importer {
public:
    Importer(const ImportOptions& o, ImportReport& r, Diagnostics& d) : opt(o), rep(r), diags(d) {}

    ~Importer() {
        std::error_code ec;
        if (!work.empty()) fs::remove_all(work, ec);
    }

    bool run() {
        outFile = fs::absolute(fs::u8path(opt.outPath));
        outDir = outFile.parent_path();
        std::error_code ec;
        if (fs::exists(outFile, ec) && !opt.force) {
            diags.error("KOMPOU8002", outFile.u8string(), "the file already exists",
                        "Pass --force to overwrite it, or choose another file with -o.");
            return false;
        }
        sourcePath = fs::absolute(fs::u8path(opt.packagePath));
        std::string packagePath = sourcePath.u8string(), uninstallerPath;
        try {
            if (isDiskImage(packagePath)) {
                rep.diskImage = true;
                if (!openDiskImage(packagePath, uninstallerPath)) return false;
                packagePath = mainPackage;
            } else {
                uninstallerPath = opt.uninstallerPath.empty()
                                      ? (sourcePath.parent_path() / fs::u8path("Uninstall " + sourcePath.filename().u8string())).u8string()
                                      : fs::absolute(fs::u8path(opt.uninstallerPath)).u8string();
            }
            main = readPackage(packagePath);
            if (!isKompouPackage(main)) return false;
        } catch (const std::exception& e) {
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot read the package: ") + e.what(),
                        "Give the path of an installer package (.pkg) or disk image (.dmg) that Kompou built, or of a .msi.");
            return false;
        }
        try {
            if (!uninstallerPath.empty() && fs::exists(fs::u8path(uninstallerPath), ec)) {
                uninstaller = readPackage(uninstallerPath);
                hasUninstaller = true;
                rep.uninstaller = rep.diskImage                   ? uninstallerOnVolume + " on the volume"
                                  : !opt.uninstallerPath.empty() ? opt.uninstallerPath
                                                                 : (fs::u8path(opt.packagePath).parent_path() /
                                                                    fs::u8path("Uninstall " + sourcePath.filename().u8string()))
                                                                       .u8string();
            }
        } catch (const std::exception& e) {
            diags.warning("KOMPOU8007", uninstallerPath, std::string("cannot read the uninstaller: ") + e.what(),
                          "The definition gets the uninstaller that Kompou writes by default.");
        }
        try {
            distribution = xml::parse(main.distribution);
            readLanguages();
            product();
            choices();
            features();
            scripts();
            uninstallerSettings();
            folders();
            if (!payloads()) return false;
            components();
        } catch (const Refused&) {
            return false;
        } catch (const std::exception& e) {
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot read the package: ") + e.what(),
                        "The package is damaged, or it is not one that Kompou built.");
            return false;
        }
        return write();
    }

private:
    // ------------------------------------------------------------------ the archive

    static bool isDiskImage(const std::string& path) {
        std::ifstream f(fs::u8path(path), std::ios::binary);
        char head[4] = {};
        f.read(head, 4);
        if (f.gcount() == 4 && std::string(head, 4) == "xar!") return false;
        f.clear();
        f.seekg(0, std::ios::end);
        auto size = f.tellg();
        if (size < 512) return false;
        f.seekg(size - std::streamoff(512));
        f.read(head, 4);
        return f.gcount() == 4 && std::string(head, 4) == "koly";
    }

    /// Reads the volume of a disk image: the packages go into the work folder, macos.dmg into `dmg`.
    bool openDiskImage(const std::string& path, std::string& uninstallerPath) {
        work = makeWorkFolder();
        std::string raw = (work / "volume.img").u8string();
        dmg::Volume volume;
        try {
            dmg::readUdif(path, raw);
            volume = dmg::readHfs(raw);
        } catch (const std::exception& e) {
            bool apfs = std::string(e.what()).find("APFS") != std::string::npos;
            diags.error("KOMPOU8010", opt.packagePath, std::string("cannot read the disk image: ") + e.what(),
                        apfs ? "Kompou reads disk images of one Mac OS Extended volume, as it writes them. Copy the .pkg out of\n"
                               "the image and import the .pkg, or make the image again with `hdiutil create -fs HFS+`."
                             : "Kompou reads disk images of one Mac OS Extended volume, compressed with zlib (UDZO), as it writes them.\n"
                               "Convert another one with `hdiutil convert <image> -format UDZO -o <new image>`, or copy the .pkg out\n"
                               "of it and import the .pkg.");
            return false;
        }
        volumeName = volume.name;
        const dmg::VolumeFile* package = nullptr;
        std::vector<const dmg::VolumeFile*> packages;
        for (auto& f : volume.files)
            if (f.path.find('/') == std::string::npos && !f.directory && endsWith(lower(f.path), ".pkg")) packages.push_back(&f);
        for (auto* f : packages)
            if (!startsWith(f->path, "Uninstall ")) package = package ? package : f;
        if (!package) {
            bool app = std::any_of(volume.files.begin(), volume.files.end(),
                                   [](auto& f) { return f.path.find('/') == std::string::npos && endsWith(lower(f.path), ".app"); });
            diags.error("KOMPOU8006", opt.packagePath,
                        app ? "the disk image holds an application to drag into a folder, not an installer package"
                            : "the disk image holds no installer package (.pkg)",
                        app ? "Kompou's disk images carry a .pkg. Define a package that installs the application into\n"
                              "MacApplicationsFolder, and build it with --target dmg."
                            : "Import a disk image that Kompou built (--target dmg).");
            return false;
        }
        mainPackage = (work / "package.pkg").u8string();
        dmg::extractFile(raw, volume, *package, mainPackage);
        std::string uninstallerName = "Uninstall " + package->path;
        for (auto* f : packages)
            if (f->path == uninstallerName) {
                uninstallerPath = (work / "uninstaller.pkg").u8string();
                uninstallerOnVolume = f->path;
                dmg::extractFile(raw, volume, *f, uninstallerPath);
            }
        packageNameOnVolume = package->path;
        // The Finder window and its picture.
        for (auto& f : volume.files) {
            if (f.path == ".DS_Store") {
                std::string ds = (work / "DS_Store").u8string();
                dmg::extractFile(raw, volume, f, ds);
                std::ifstream in(fs::u8path(ds), std::ios::binary);
                try {
                    finder = dmg::readDsStore(std::string(std::istreambuf_iterator<char>(in), {}));
                } catch (const std::exception& e) {
                    rep.notes.push_back(std::string("The .DS_Store of the disk image cannot be read (") + e.what() +
                                        "): macos.dmg.window and iconSize are left to their defaults.");
                }
            }
        }
        for (auto& f : volume.files)
            if (startsWith(f.path, ".background/") && !f.directory && f.path.find('/', 12) == std::string::npos) {
                backgroundName = f.path.substr(12);
                if (!isPlainName(backgroundName, kWindows)) {
                    refuseName(f.path);
                    return false;
                }
                backgroundBytesPath = (work / "background").u8string();
                dmg::extractFile(raw, volume, f, backgroundBytesPath);
            }
        return true;
    }

    void refuseName(const std::string& path) {
        diags.error("KOMPOU8004", opt.packagePath,
                    "cannot write " + path + ": " + (kWindows ? "Windows does not allow this name" : "this is not the name of a file"),
                    kWindows ? "Import the package on macOS or Linux." : "The package is damaged, or it is not one that Kompou built.");
    }

    /// Refuses a path of a Payload, below `root`, that would be written elsewhere: through its name, or through a symbolic link
    /// that the Payload, or an earlier import, made. It looks at the disk, which knows the names that are equal there.
    void checkWritable(const fs::path& root, const std::string& path) {
        const auto parts = split(path, '/');
        fs::path at = root;
        for (size_t i = 0; i < parts.size(); ++i) {
            if (!isPlainName(parts[i], kWindows)) {
                refuseName(path);
                throw Refused();
            }
            at /= fs::u8path(parts[i]);
            std::error_code ec;
            if (i + 1 < parts.size() && fs::is_symlink(fs::symlink_status(at, ec))) {
                diags.error("KOMPOU8004", opt.packagePath, "cannot write " + path + ": " + at.u8string() + " is a symbolic link",
                            "Kompou puts no files below a symbolic link: do not trust the package if it is not yours. If the link is\n"
                            "from an earlier import, choose an empty output folder.");
                throw Refused();
            }
        }
    }

    bool isKompouPackage(const PackageArchive& p) {
        std::string generator;
        if (p.productArchive)
            for (auto& c : p.components) {
                auto info = xml::parse(c.packageInfo);
                generator = info.attributeOr("generator-version");
                if (!generator.empty()) break;
            }
        if (!startsWith(generator, "Kompou ")) {
            diags.error("KOMPOU8005", opt.packagePath, "the package was not built by Kompou",
                        "kompou import reads the .pkg and .dmg files that Kompou builds. Packages of other tools are not\n"
                        "supported yet: write the definition by hand (docs/macos.md), with the folders and files of the package.");
            return false;
        }
        generatorVersion = generator.substr(7);
        auto root = xml::parse(p.distribution);
        if (auto* prod = root.child("product"); prod && endsWith(prod->attributeOr("id"), ".uninstaller") && p.components.size() == 1 &&
                                                 p.components[0].name == "uninstaller.pkg") {
            diags.error("KOMPOU8008", opt.packagePath, "this is the uninstaller of a product, not its installer package",
                        "Import the installer package; the uninstaller next to it is read with it.");
            return false;
        }
        return true;
    }

    const ComponentFolder* folderNamed(const PackageArchive& p, const std::string& folder) const {
        for (auto& c : p.components)
            if (c.name == folder) return &c;
        return nullptr;
    }

    /// The text of the script `name` ("./postinstall") in the Scripts of a component package; "" when there is none.
    std::string scriptOf(const PackageArchive& p, const std::string& folder, const std::string& file) const {
        auto* c = folderNamed(p, folder);
        if (!c || !c->scripts) return {};
        for (auto& f : readArchivedFiles(p.xar, *c->scripts))
            if (f.entry.path == file) return f.data;
        return {};
    }

    // ------------------------------------------------------------------ the Distribution

    /// The languages of a package with several (pkg/Languages.h), the first culture of the build first.
    void readLanguages() {
        const std::string file = ".lproj/Localizable.strings";
        for (auto& [path, data] : main.resources)
            if (endsWith(path, file)) languages.push_back({path.substr(0, path.size() - file.size()), {}, readStringsFile(data)});
        std::vector<std::string> names;
        for (auto& l : languages) names.push_back(l.name);
        const auto cultures = culturesOf(names);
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
        if (auto* t = distribution.child("title")) names = shown(t->text);
        name = names[0];
        auto* prod = distribution.child("product");
        if (!prod) throw std::runtime_error("the Distribution has no <product>");
        identifier = prod->attributeOr("id");
        version = prod->attributeOr("version");
        if (auto* o = distribution.child("options")) hostArchitectures = o->attributeOr("hostArchitectures");
        if (auto* d = distribution.child("domains")) {
            bool system = d->attributeOr("enable_localSystem") == "true", home = d->attributeOr("enable_currentUserHome") == "true";
            scope = system && home ? "perUserOrMachine" : home ? "perUser" : "";
        }
        if (auto* v = distribution.child("volume-check"))
            if (auto* a = v->child("allowed-os-versions"))
                if (auto* os = a->child("os-version")) minimumSystemVersion = os->attributeOr("min");
        for (auto& e : distribution.children)
            if (e.name == "pkg-ref" && e.attribute("id") && !trimmed(e.text).empty()) {
                std::string ref = trimmed(e.text);
                if (ref[0] == '#') ref = ref.substr(1);
                packageFiles[*e.attribute("id")] = ref;
            }
        if (auto* s = distribution.child("script")) script = s->text;
        if (identifier.empty()) throw std::runtime_error("the Distribution has no product id");
        for (auto& c : main.components) {
            auto info = xml::parse(c.packageInfo);
            if (info.attributeOr("install-location", "/") != "/")
                throw std::runtime_error(c.name + " is not installed to /, as the packages of Kompou are");
        }
        time = parseIsoTime(main.xar.creationTime).value_or(0);
        rep.time = time;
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
            c.selected = e.attributeOr("start_selected", "true").find("true") != std::string::npos;
            c.selectedScript = e.attributeOr("selected");
            for (auto* ref : e.all("pkg-ref")) c.packages.push_back(ref->attributeOr("id"));
            choiceById[c.id] = c;
        }
        std::function<void(const xml::Node&, std::vector<const ChoiceNode*>&)> lines = [&](const xml::Node& n, std::vector<const ChoiceNode*>& out) {
            for (auto* line : n.all("line")) {
                auto it = choiceById.find(line->attributeOr("choice"));
                if (it == choiceById.end()) throw std::runtime_error("the outline names a choice that is not there");
                out.push_back(&it->second);
                lines(*line, it->second.children);
            }
        };
        auto* outline = distribution.child("choices-outline");
        if (!outline) throw std::runtime_error("the Distribution has no choices-outline");
        lines(*outline, outlineTop);
    }

    std::string packageFile(const std::string& refId) const {
        auto it = packageFiles.find(refId);
        if (it == packageFiles.end()) throw std::runtime_error("no package for " + refId);
        return it->second;
    }

    void features() {
        const std::string prefix = identifier + ".";
        std::function<void(const ChoiceNode&, const std::string&)> feature = [&](const ChoiceNode& c, const std::string& parent) {
            FeatureDecl f;
            f.parent = parent;
            std::vector<const ChoiceNode*> children = c.children;
            const ChoiceNode* files = &c;
            if (!children.empty() && children[0]->id == c.id + "$files") {
                files = children[0];
                children.erase(children.begin());
            }
            if (!files->packages.empty()) f.folder = packageFile(files->packages[0]);
            std::string suffix = startsWith(c.id, prefix) ? c.id.substr(prefix.size()) : c.id;
            if (!f.folder.empty() && endsWith(f.folder, ".pkg")) f.id = f.folder.substr(0, f.folder.size() - 4);
            else f.id = lower(c.title[0]) == suffix ? c.title[0] : suffix;  // a feature without files: its title is its id by default
            if (!f.folder.empty() && !isPlainName(f.id, kWindows)) throw std::runtime_error("a bad package name: " + f.folder);
            if (lower(f.id) != suffix)
                note("the choice " + c.id + " does not match the feature id '" + f.id + "' as Kompou names it");
            f.title = c.title;
            f.description = c.description;
            f.hidden = !c.visible;
            if (c.selected && !c.enabled) f.allowAbsent = false;
            else if (!c.selected) f.level = c.enabled ? 2 : 0;
            featureByChoice[c.id] = f.id;
            featureList.push_back(f);
            for (auto* child : children) feature(*child, f.id);
        };
        for (auto* c : outlineTop) {
            if (c->id == prefix + "preinstall" || c->id == prefix + "postinstall") {
                std::string folder = c->packages.empty() ? std::string() : packageFile(c->packages[0]);
                auto* pkg = folderNamed(main, folder);
                if (pkg && !pkg->payload) {
                    (c->id == prefix + "preinstall" ? preinstallFolder : postinstallFolder) = folder;
                    continue;
                }
            }
            if (startsWith(c->id, prefix + "leftout$")) continue;  // made from the features
            if (startsWith(c->id, prefix + "previous$")) {
                previous.push_back(c);
                continue;
            }
            feature(*c, "");
        }
        rep.features = featureList.size();
    }

    // ------------------------------------------------------------------ scripts, uninstaller, folders

    void scripts() {
        if (!preinstallFolder.empty()) preinstall = scriptOf(main, preinstallFolder, "./preinstall");
        if (!postinstallFolder.empty()) postinstall = scriptOf(main, postinstallFolder, "./postinstall");
        // The folders that the scripts keep: they tell the folders that macos.pkg.installLocations moved.
        for (auto& c : main.components) {
            if (endsWith(c.name, "-previous.pkg")) sharedFrom(scriptOf(main, c.name, "./postinstall"));
            if (endsWith(c.name, "-leftout.pkg")) sharedFrom(scriptOf(main, c.name, "./preinstall"));
        }
        // The message about a newer release (majorUpgrade).
        for (auto* marker : {"my.result.message = ", "my.result.message = system.localizedString("})
            if (auto message = jsStringAfter(script, marker)) newerMessages = shown(*message);
    }

    void sharedFrom(const std::string& text) {
        if (text.empty() || haveShared) return;
        shared = shellLines(text, "shared");
        haveShared = true;
    }

    void uninstallerSettings() {
        if (!hasUninstaller) return;
        auto root = xml::parse(uninstaller.distribution);
        std::string title = root.child("title") ? root.child("title")->text : std::string();
        if (title == name + " (アンインストール)") japanese = true;
        else if (title != name + " (Uninstall)") note("the uninstaller has the title '" + title + "', which Kompou does not write for " + name);
        std::string post = scriptOf(uninstaller, "uninstaller.pkg", "./postinstall");
        haveShared = false;
        sharedFrom(post);
        uninstallHook = scriptOf(uninstaller, "uninstaller.pkg", "./uninstall");
    }

    /// The folders of macOS, with the paths that macos.pkg.installLocations gave them.
    void folders() {
        for (auto& f : macFolders()) folderPath[f.id] = f.path;
        if (!haveShared) return;
        std::set<std::string> standard;
        for (auto& s : sharedFolders({})) standard.insert(s);
        std::vector<std::string> extra;
        for (auto& s : shared)
            if (!standard.count(s)) extra.push_back("/" + s);
        // The deepest ones: installLocations adds the folders above a path too.
        for (auto& e : extra) {
            bool above = std::any_of(extra.begin(), extra.end(), [&](auto& o) { return startsWith(o, e + "/"); });
            if (!above) moved.push_back(e);
        }
    }

    /// Gives each moved folder (from the scripts, or a folder of the payload under no folder of macOS) a MacFolder id.
    void assignMoved(const std::set<std::string>& used) {
        std::set<std::string> taken;
        for (auto& path : moved) {
            const MacFolder* pick = nullptr;
            auto free = [&](const MacFolder& f) {
                if (taken.count(f.id) || ((scope == "perUser" || scope == "perUserOrMachine") && f.systemOnly)) return false;
                std::string p = f.path;
                return std::none_of(used.begin(), used.end(), [&](auto& u) { return (u == p || startsWith(u, p + "/")) && !startsWith(u, path); });
            };
            for (auto& f : macFolders())
                if (!pick && free(f) && nameOf(f.path) == nameOf(path)) pick = &f;
            for (auto& f : macFolders())
                if (!pick && free(f)) pick = &f;
            if (!pick) throw std::runtime_error("no folder of macOS is left for " + path);
            taken.insert(pick->id);
            folderPath[pick->id] = path;
            installLocations.push_back({pick->id, path});
        }
        if (!installLocations.empty()) {
            std::string list;
            for (auto& [id, path] : installLocations) list += (list.empty() ? "" : ", ") + id + ": " + path;
            note("macos.pkg.installLocations: the ids of the folders were chosen (" + list + "); any id gives the same package");
        }
    }

    // ------------------------------------------------------------------ the payloads

    bool payloads() {
        std::set<std::string> used;  // the folders that have files, for assignMoved
        for (auto& f : featureList) {
            if (f.folder.empty()) continue;
            auto* c = folderNamed(main, f.folder);
            if (!c || !c->payload) throw std::runtime_error(f.folder + " has no Payload");
            auto& entries = payload[f.id];
            fs::path root = outDir / "files" / fs::u8path(f.id);
            std::ofstream out;
            std::string link;
            bool failed = false;
            readArchived(
                main.xar, *c->payload,
                [&](const CpioEntry& e) {
                    PayloadEntry x;
                    if (e.path == "." || e.path == "./") x.path = "/";
                    else if (startsWith(e.path, "./")) x.path = e.path.substr(1);
                    else throw std::runtime_error("a path that does not start with ./ in " + f.folder + ": " + e.path);
                    for (auto& part : split(x.path.substr(1), '/'))
                        if (x.path != "/" && (part.empty() || part == "." || part == ".."))
                            throw std::runtime_error("a bad path in " + f.folder + ": " + e.path);
                    x.kind = e.isDirectory() ? 'd' : e.isLink() ? 'l' : e.isFile() ? 'f' : 'o';
                    if (x.path == "/" && x.kind != 'd') throw std::runtime_error("a bad path in " + f.folder + ": " + e.path);
                    if (x.kind == 'o') throw std::runtime_error("a special file in " + f.folder + ": " + e.path);
                    x.mode = e.mode & 07777;
                    x.gid = e.gid;
                    entries.push_back(x);
                    if (x.kind == 'd') return;
                    used.insert(parentOf(x.path));
                    ++rep.files;
                    link.clear();
                    checkWritable(root, x.path.substr(1));
                    if (x.kind == 'f') {
                        fs::path p = root / fs::u8path(x.path.substr(1));
                        std::error_code ec;
                        if (fs::is_symlink(fs::symlink_status(p, ec))) fs::remove(p, ec);  // else its target is written
                        fs::create_directories(p.parent_path(), ec);
                        out = std::ofstream(p, std::ios::binary | std::ios::trunc);
                        if (!out) {
                            diags.error("KOMPOU8004", p.u8string(), "cannot write " + p.u8string(), "Check the output folder.");
                            failed = true;
                        }
                    }
                },
                [&](const char* p, size_t n) {
                    if (entries.back().kind == 'l') link.append(p, n);
                    else if (out.is_open()) out.write(p, std::streamsize(n));
                },
                [&] {
                    auto& x = entries.back();
                    if (x.kind == 'f' && out.is_open()) {
                        out.close();
                        if (!out) {
                            diags.error("KOMPOU8004", x.path, "cannot write the file " + x.path, "Check the output folder.");
                            failed = true;
                        }
                        if (x.mode & 0111) {
                            std::error_code ec;
                            fs::permissions(root / fs::u8path(x.path.substr(1)),
                                            fs::perms::owner_exec | fs::perms::group_exec | fs::perms::others_exec, fs::perm_options::add, ec);
                        }
                    } else if (x.kind == 'l') {
                        fs::path p = root / fs::u8path(x.path.substr(1));
                        std::error_code ec;
                        fs::create_directories(p.parent_path(), ec);
                        fs::remove(p, ec);
                        fs::create_symlink(fs::u8path(link), p, ec);
                        if (ec && !linkWarned) {
                            linkWarned = true;
                            diags.warning("KOMPOU8009", p.u8string(), "cannot make the symbolic link " + p.u8string() + ": " + ec.message(),
                                          "On Windows, turn on the developer mode (or run as administrator) to make symbolic links, or\n"
                                          "import the package on macOS or Linux.");
                        }
                    }
                });
            if (failed) return false;
        }
        // Folders of the payload under no folder of macOS: macos.pkg.installLocations moved one there, and nothing said where.
        for (auto& u : used) {
            if (std::any_of(moved.begin(), moved.end(), [&](auto& m) { return u == m || startsWith(u, m + "/"); })) continue;
            bool under = std::any_of(macFolders().begin(), macFolders().end(),
                                     [&](auto& f) { return u == f.path || startsWith(u, std::string(f.path) + "/"); });
            if (under) continue;
            std::string top = "/" + split(u.substr(1), '/')[0];
            if (std::find(moved.begin(), moved.end(), top) == moved.end()) moved.push_back(top);
            guessedMoved = true;
        }
        if (guessedMoved)
            note("some files are under no folder of macOS: a folder moved there with macos.pkg.installLocations was guessed; the "
                 "uninstaller of the definition may keep other folders than the original one");
        assignMoved(used);
        return true;
    }

    // ------------------------------------------------------------------ directories and components

    /// The directory id of an absolute folder path, made with the folders above it when needed.
    std::string directoryOf(const std::string& path) {
        if (auto it = dirIds.find(path); it != dirIds.end()) return it->second;
        if (path == "/Applications" && ownApplications) {
            std::string id = uniqueDir("Applications");
            directories.push_back({id, "MacApplicationsFolder", "."});
            return dirIds[path] = id;
        }
        // The folder of macOS that it is, or the deepest one above it.
        std::string best, bestPath;
        for (auto& [id, p] : folderPath) {
            if (path == p) return dirIds[path] = id;
            if (startsWith(path, p + "/") && p.size() > bestPath.size()) best = id, bestPath = p;
        }
        if (best.empty()) throw std::runtime_error("no folder of macOS holds " + path);
        std::string parent = path == bestPath ? best : parentOf(path) == bestPath ? best : directoryOf(parentOf(path));
        std::string id = uniqueDir(nameOf(path), parent);
        directories.push_back({id, parent, nameOf(path)});
        return dirIds[path] = id;
    }

    std::string uniqueDir(const std::string& dirName, const std::string& parent = {}) {
        std::string base = toMsiIdentifier(dirName);
        if (base.size() > 60) base.resize(60);
        std::string id = base;
        if (usedDirIds.count(id) && !parent.empty() && !findFolder(parent)) {
            std::string qualified = toMsiIdentifier(parentName[parent] + "_" + dirName);
            if (qualified.size() <= 60) id = qualified;
        }
        for (int n = 2; usedDirIds.count(id) || findFolder(id); ++n) id = base + "_" + std::to_string(n);
        usedDirIds.insert(id);
        parentName[id] = dirName;
        return id;
    }

    static bool findFolder(const std::string& id) { return findMacFolder(id) != nullptr; }

    void components() {
        for (auto& [feature, entries] : payload)
            for (auto& e : entries)
                if (e.path == "/Applications" && e.kind == 'd' && e.mode == 0755 && e.gid == 0) ownApplications = true;
        std::set<std::string> usedComponents;
        for (auto& f : featureList) {
            auto it = payload.find(f.id);
            if (it == payload.end()) continue;
            auto& entries = it->second;
            // Files by folder; folders with nothing in them.
            std::map<std::string, std::vector<const PayloadEntry*>> byFolder;
            std::vector<std::string> order;
            std::set<std::string> parents;
            for (auto& e : entries)
                if (e.path != "/") parents.insert(parentOf(e.path));
            for (auto& e : entries) {
                std::string folder = e.kind == 'd' ? e.path : parentOf(e.path);
                if (e.kind == 'd' && (parents.count(e.path) || e.path == "/")) continue;  // made for what is in it
                if (!byFolder.count(folder)) order.push_back(folder);
                auto& list = byFolder[folder];
                if (e.kind != 'd') list.push_back(&e);
            }
            for (auto& folder : order) {
                std::string dir = directoryOf(folder);
                std::string id = dir;
                if (usedComponents.count(id)) id = toMsiIdentifier(f.id + "_" + dir);
                for (int n = 2; usedComponents.count(id); ++n) id = toMsiIdentifier(f.id + "_" + dir) + "_" + std::to_string(n);
                if (id.size() > 72) id = toMsiIdentifier(f.id) + "_" + std::to_string(usedComponents.size() + 1);
                usedComponents.insert(id);
                Js c = Js::object();
                c.set("directory", Js::text(dir));
                c.set("feature", Js::text(f.id));
                if (!byFolder[folder].empty()) {
                    Js files = Js::array(true);
                    for (auto* e : byFolder[folder])
                        files.push(objectOf({{"source", Js::text("files/" + f.id + e->path)}}));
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
        if (std::find(rep.notes.begin(), rep.notes.end(), n) == rep.notes.end()) rep.notes.push_back(n);
    }

    /// A text of the definition; loc(`id`) when it differs between the languages.
    Js localized(const Texts& texts, const std::string& id) {
        if (std::all_of(texts.begin(), texts.end(), [&](auto& t) { return t == texts[0]; })) return Js::text(texts[0]);
        strings.emplace_back(id, texts);
        Js loc;
        loc.raw = "loc(" + ts::q(id) + ")";
        return loc;
    }

    /// Writes a page or picture of the installer into macos/, or the one of each language into macos/<language>/, and sets
    /// `value` to its path. An .rtfd page is a folder.
    bool page(const std::string& element, const std::string& key, const std::string& id, Js& value) {
        auto* e = distribution.child(element);
        if (!e) return true;
        const std::string file = e->attributeOr("file");
        bool written = true;
        auto copy = [&](const std::string& from, const std::string& to) {
            std::vector<const std::pair<std::string, std::string>*> files;
            for (auto& r : main.resources) {
                if (r.first != from && !startsWith(r.first, from + "/")) continue;
                if (r.first.find('\\') != std::string::npos) return false;  // on Windows, the name would be a path
                files.push_back(&r);
            }
            for (auto* f : files) written = written && save(to + f->first.substr(from.size()), f->second);
            return !files.empty();
        };
        if (!file.empty() && file.find_first_of("/\\") == std::string::npos) {
            Texts paths;
            if (copy(file, "macos/" + file)) paths.push_back("macos/" + file);
            else
                for (auto& l : languages)
                    if (copy(l.name + ".lproj/" + file, "macos/" + l.name + "/" + file)) paths.push_back("macos/" + l.name + "/" + file);
            if (paths.size() == 1 || (!paths.empty() && paths.size() == languages.size())) value = localized(paths, id);
        }
        if (value.empty()) note("left out: macos.pkg." + key + ", whose file cannot be read back: Resources/" + file);
        return written;
    }

    bool save(const std::string& rel, const std::string& bytes, bool executable = false) {
        if (writeBytes(outDir / fs::u8path(rel), bytes, executable)) return true;
        diags.error("KOMPOU8004", rel, "cannot write " + (outDir / fs::u8path(rel)).u8string(), "Check the output folder.");
        return false;
    }

    bool copyFile(const std::string& from, const std::string& rel) {
        std::ifstream in(fs::u8path(from), std::ios::binary);
        return save(rel, std::string(std::istreambuf_iterator<char>(in), {}));
    }

    bool write() {
        Js root = Js::object(true);
        Js prod = Js::object(true);
        prod.set("name", localized(names, "ProductName"));
        std::string manufacturer = split(identifier, '.').size() > 1 ? split(identifier, '.')[1] : identifier;
        prod.set("manufacturer", Js::text(manufacturer), "Not in a .pkg: change it to the name of the company.");
        prod.set("version", Js::text(version));
        prod.set("upgradeCode", Js::text(formatGuid(uuidV5(kKompouNamespace, "kompou import upgradeCode " + identifier))),
                 "Not in a .pkg: made from the identifier. Use the UpgradeCode of the product's .msi when it has one.");
        if (!scope.empty()) prod.set("scope", Js::text(scope));
        if (japanese && languages.empty()) prod.set("language", Js::number(1041), "The uninstaller speaks Japanese.");
        root.set("product", prod);
        note("product.manufacturer and product.upgradeCode are not in a .pkg: the definition has made-up values");

        bool receipts = std::any_of(featureList.begin(), featureList.end(), [](auto& f) { return !f.folder.empty(); });
        if (!newerMessages.empty()) {
            Texts standard;
            for (auto& n : names) standard.push_back("A newer version of " + n + " is already installed.");
            if (newerMessages != standard)
                root.set("majorUpgrade", objectOf({{"downgradeErrorMessage", localized(newerMessages, "NewerVersion")}}));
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
        if (!jComponents.empty())
            root.set("components", jComponents, "One component per folder of a feature: a .pkg has no components, and they do not change it.");
        if (!jComponents.empty()) note("the components are one per folder of a feature: a .pkg has none");

        Js mac = Js::object(true);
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
            if (!to.empty())
                note("a .pkg has languages without a region (" + from + "): macos.pkg.cultures and strings/ have " + to);
        }
        for (auto& [element, id] : {std::pair{"welcome", "Welcome"}, {"readme", "Readme"}, {"license", "License"}, {"conclusion", "Conclusion"}}) {
            Js value;
            if (!page(element, element, id, value)) return false;
            if (!value.empty()) pkg.set(element, value);
        }
        Js light, dark;
        if (!page("background", "background", "Background", light)) return false;
        if (!light.empty()) {
            // The dark picture and the placement, where they are not the defaults (ir::MacPkg), need the long form.
            const ir::MacPkg defaults;
            auto* e = distribution.child("background");
            const auto alignment = e->attributeOr("alignment", defaults.backgroundAlignment);
            const auto scaling = e->attributeOr("scaling", defaults.backgroundScaling);
            Js background = Js::object();
            if (!page("background-darkAqua", "background.dark", "BackgroundDark", dark)) return false;
            background.set("file", light);
            if (!dark.empty()) background.set("dark", dark);
            if (alignment != defaults.backgroundAlignment) background.set("alignment", Js::text(alignment));
            if (scaling != defaults.backgroundScaling) background.set("scaling", Js::text(scaling));
            pkg.set("background", background.members.size() > 1 ? background : light);
        }
        if (!preinstallFolder.empty()) {
            if (!save("macos/preinstall", preinstall, true)) return false;
            pkg.set("preinstall", Js::text("macos/preinstall"));
        }
        if (!postinstallFolder.empty()) {
            if (!save("macos/postinstall", postinstall, true)) return false;
            pkg.set("postinstall", Js::text("macos/postinstall"));
        }
        if (!installLocations.empty()) {
            Js locations = Js::object();
            for (auto& [id, path] : installLocations) locations.set(id, Js::text(path));
            pkg.set("installLocations", locations);
        }
        if (!previous.empty()) {
            Js prev = Js::object();
            for (auto* c : previous) {
                if (c->packages.empty()) continue;
                std::string file = packageFile(c->packages[0]);
                if (!endsWith(file, "-previous.pkg")) continue;
                Js became = Js::array();
                if (startsWith(c->selectedScript, "allSelected("))
                    for (auto id : quotedIds(c->selectedScript)) {
                        // A feature with features below it is selected by the choice of its files ("<id>$files").
                        if (endsWith(id, "$files")) id.resize(id.size() - 6);
                        auto it = featureByChoice.find(id);
                        if (it != featureByChoice.end()) became.push(Js::text(it->second));
                    }
                prev.set(file.substr(0, file.size() - 13), became);
            }
            pkg.set("previousFeatures", prev);
        }
        if (hasUninstaller && !uninstallHook.empty()) {
            if (!save("macos/uninstall", uninstallHook, true)) return false;
            pkg.set("uninstaller", objectOf({{"script", Js::text("macos/uninstall")}}));
        } else if (!hasUninstaller && receipts) {
            if (rep.diskImage) {
                pkg.set("uninstaller", Js::boolean(false), "The disk image has no uninstaller.");
            } else {
                diags.warning("KOMPOU8007", opt.packagePath, "the uninstaller was not found next to the package",
                              "The definition gets the uninstaller that Kompou writes by default. If the release had one with a\n"
                              "script (macos.pkg.uninstaller.script), add it; pass --uninstaller <file> to read it.");
                note("the uninstaller was not read: the definition has the default one");
            }
        }
        mac.set("pkg", pkg);

        if (rep.diskImage) {
            Js d = Js::object();
            if (dmg::hfsName(volumeName) != dmg::hfsName(name)) d.set("volumeName", Js::text(volumeName));
            if (!backgroundName.empty()) {
                if (!copyFile(backgroundBytesPath, "macos/" + backgroundName)) return false;
                d.set("background", Js::text("macos/" + backgroundName));
            }
            int defaultWidth = 640, defaultHeight = 400;
            if (!backgroundBytesPath.empty()) {
                std::ifstream in(fs::u8path(backgroundBytesPath), std::ios::binary);
                std::string head(24, '\0');
                in.read(head.data(), 24);
                auto [w, h] = dmg::pngSize(head);
                if (w > 0) defaultWidth = w;
                if (h > 0) defaultHeight = h;
            }
            if (finder.width > 0 && (finder.width != defaultWidth || finder.height != defaultHeight))
                d.set("window", objectOf({{"width", Js::number(finder.width)}, {"height", Js::number(finder.height)}}));
            if (finder.iconSize > 0 && finder.iconSize != 128) d.set("iconSize", Js::number(finder.iconSize));
            if (dmg::hfsName(packageNameOnVolume) != dmg::hfsName(dmg::fileNameFor(name) + ".pkg"))
                note("the package on the volume is " + packageNameOnVolume + ", not the name Kompou gives it");
            if (!d.empty()) mac.set("dmg", d);
        }
        root.set("macos", mac);
        if (main.xar.signature) note("the package was signed: build with --signing to sign the rebuilt one (docs/signing.md)");
        if (generatorVersion != KOMPOU_VERSION)
            note("built by Kompou " + generatorVersion + ": a rebuild by this Kompou (" + std::string(KOMPOU_VERSION) +
                 ") differs in generator-version and in what the versions changed");

        std::string fileName = ts::commentText(sourcePath.filename().u8string());
        std::string target = rep.diskImage ? "dmg" : "pkg";
        std::string ts = "// Imported from " + fileName + " by `kompou import` (Kompou " + KOMPOU_VERSION + ").\n"
                         "//\n"
                         "// Rebuild it with the time of the original and compare the result with it:\n"
                         "//   SOURCE_DATE_EPOCH=" + std::to_string(time) + " kompou build " + outFile.filename().u8string() +
                         " --target " + target + " -o rebuilt." + target + "\n" +
                         (rep.diskImage ? "//   (the packages are on the volumes of the two disk images)\n"
                                        : "//   kompou diff \"" + fileName + "\" rebuilt.pkg\n");
        if (!rep.notes.empty()) {
            ts += "//\n// Not carried over exactly:\n";
            for (auto& n : rep.notes) ts += "//   - " + ts::commentText(n) + "\n";
        }
        for (size_t i = 0; i < languages.size() && !strings.empty(); ++i) {
            std::vector<std::pair<std::string, std::string>> texts;
            for (auto& [id, text] : strings) texts.emplace_back(id, text[i]);
            if (!save("strings/" + languages[i].culture + ".json", ir::stringFileOf(languages[i].culture, texts))) return false;
        }
        ts += std::string("import { defineProduct") + (strings.empty() ? "" : ", loc") + " } from \"kompou\";\n\nexport default defineProduct(" +
              ts::renderJs(root, 0, 30) + ");\n";
        std::error_code ec;
        fs::create_directories(outDir, ec);
        std::ofstream f(outFile, std::ios::binary | std::ios::trunc);
        f << ts;
        if (!f) {
            diags.error("KOMPOU8004", outFile.u8string(), "cannot write the definition", "Check the output path.");
            return false;
        }
        return true;
    }

    struct Directory {
        std::string id, parent, name;
    };

    const ImportOptions& opt;
    ImportReport& rep;
    Diagnostics& diags;
    fs::path outFile, outDir, sourcePath, work;

    PackageArchive main, uninstaller;
    bool hasUninstaller = false;
    std::string mainPackage, generatorVersion;
    xml::Node distribution;
    std::vector<Language> languages;  // of a package with several; else empty

    // The disk image.
    std::string volumeName, packageNameOnVolume, uninstallerOnVolume, backgroundName, backgroundBytesPath;
    dmg::FinderSettings finder;

    // The product.
    std::string name, identifier, version, hostArchitectures, scope, minimumSystemVersion, script;  // the name is the first of `names`
    Texts names{std::string()}, newerMessages;
    std::vector<std::pair<std::string, Texts>> strings;  // the texts of loc(), by id
    int64_t time = 0;
    bool japanese = false;
    std::map<std::string, std::string> packageFiles;  // pkg-ref id -> "Main.pkg"
    std::map<std::string, ChoiceNode> choiceById;
    std::vector<const ChoiceNode*> outlineTop;
    std::vector<FeatureDecl> featureList;
    std::map<std::string, std::string> featureByChoice;
    std::vector<const ChoiceNode*> previous;
    std::string preinstallFolder, postinstallFolder, preinstall, postinstall, uninstallHook;
    std::vector<std::string> shared;
    bool haveShared = false;

    // Folders.
    std::map<std::string, std::string> folderPath;  // MacFolder id -> path, with installLocations
    std::vector<std::string> moved;                 // the paths of folders that installLocations moved
    std::vector<std::pair<std::string, std::string>> installLocations;
    bool guessedMoved = false, ownApplications = false, linkWarned = false;
    std::map<std::string, std::vector<PayloadEntry>> payload;  // feature -> its Payload
    std::map<std::string, std::string> dirIds;           // path -> directory id
    std::set<std::string> usedDirIds;
    std::map<std::string, std::string> parentName;       // directory id -> its name
    std::vector<Directory> directories;
    Js jComponents = Js::object(true);
};

} // namespace

bool isPlainName(const std::string& name, bool windows) {
    if (name.empty() || name == "." || name == ".." || name.find('/') != std::string::npos) return false;
    return !windows || (name.find_first_of("\\:") == std::string::npos && name.back() != '.' && name.back() != ' ');
}

bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags) {
    Importer imp(opt, report, diags);
    return imp.run() && !diags.hasErrors();
}

} // namespace kompou::pkg
