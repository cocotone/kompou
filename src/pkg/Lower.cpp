#include "pkg/Lower.h"

#include "core/Text.h"
#include "pkg/Bom.h"
#include "pkg/Cpio.h"
#include "pkg/Identifiers.h"
#include "pkg/Names.h"
#include "pkg/Uninstaller.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

constexpr uint32_t kDir = 0040000, kReg = 0100000;
constexpr uint32_t kWheel = 0, kAdmin = 80;

std::string lower(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// "/Library/Fonts" -> "./Library/Fonts"; "/" -> ".".
std::string payloadPath(const std::string& absolute) { return absolute == "/" ? "." : "." + absolute; }

/// "/Library/Fonts" -> "/Library"; "/Library" -> "/".
std::string parentOf(const std::string& absolute) {
    auto slash = absolute.rfind('/');
    return slash == 0 || slash == std::string::npos ? "/" : absolute.substr(0, slash);
}

/// "./Library/Fonts" -> "/Library/Fonts": a payload path in a message.
std::string installPath(const std::string& payload) { return payload == "." ? "/" : payload.substr(1); }

/// "./Library/Fonts" -> "./Library"; "./Library" -> ".".
std::string folderOf(const std::string& payload) { return payload == "." ? std::string() : payload.substr(0, payload.rfind('/')); }

bool sameContent(const std::string& a, const std::string& b) {
    std::ifstream fa(fs::u8path(a), std::ios::binary), fb(fs::u8path(b), std::ios::binary);
    std::string ba(size_t(1) << 16, '\0'), bb = ba;
    while (fa && fb) {
        fa.read(ba.data(), std::streamsize(ba.size()));
        fb.read(bb.data(), std::streamsize(bb.size()));
        if (fa.gcount() != fb.gcount() || ba.compare(0, size_t(fa.gcount()), bb, 0, size_t(fb.gcount())) != 0) return false;
    }
    return !fa && !fb;
}

const char* const kEqualNames = "which are the same to a Mac";
const char* const kOneSpelling = "The disk of a Mac does not tell upper and lower case apart by default, nor a letter with an accent from the\n"
                                 "letter and the accent. ";

std::string extensionOf(const std::string& path) { return lower(fs::u8path(path).extension().u8string()); }

std::string firstBytes(const std::string& path, size_t n) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    std::string buf(n, '\0');
    in.read(buf.data(), std::streamsize(n));
    buf.resize(size_t(std::max<std::streamsize>(in.gcount(), 0)));
    return buf;
}

/// The payload of one component package: its files and every folder above them.
class PayloadBuilder {
public:
    PayloadBuilder(const std::set<std::string>& ownDirs, Diagnostics& d) : ownDirs_(ownDirs), d_(d) {}

    void directory(const std::string& absolute, const std::string& where) {
        for (std::string abs = absolute;; abs = parentOf(abs)) {
            std::string p = payloadPath(abs);
            if (auto it = items_.find(p); it != items_.end()) {
                if (!it->second.directory && filesAsFolders_.insert(p).second) twice(abs, where);
                return;
            }
            checkSpelling(p, where);
            PayloadItem item;
            item.path = p;
            item.directory = true;
            item.gid = kWheel;
            item.mode = kDir | 0755;
            if (abs == "/Applications" && !ownDirs_.count(abs)) {
                item.mode = kDir | 0775;
                item.gid = kAdmin;
            }
            add(item, where);
            if (abs == "/") return;
        }
    }

    void file(const std::string& absolute, const std::string& source, const std::string& where) {
        std::string p = payloadPath(absolute);
        std::error_code ec;
        std::string link = linkTarget(source);
        uint64_t size = link.empty() ? uint64_t(fs::file_size(fs::u8path(source), ec)) : link.size();
        if (ec) return;  // reported by pkg::check
        if (size > CpioWriter::kMaxFileSize) {
            d_.error("KOMPOU4101", where, source + " is 8 GiB or larger, which a .pkg cannot carry",
                     "Split the file, or ship it another way (a download on first start).");
            return;
        }
        if (auto it = items_.find(p); it != items_.end()) {
            if (it->second.directory || it->second.source != source) twice(absolute, where);
            return;
        }
        directory(parentOf(absolute), where);
        checkSpelling(p, where);
        PayloadItem item;
        item.path = p;
        item.source = source;
        item.size = size;
        item.gid = kWheel;
        item.mode = link.empty() ? kReg | filePermissions(firstBytes(source, 8)) : kLinkMode;
        item.link = link;
        add(item, where);
        if (!link.empty()) links_.push_back(p);
    }

    /// Where the entry `path` is declared.
    const std::string& where(const std::string& path) const { return where_.at(path); }

    /// Reports the symbolic links that do not lead to something in the package (KOMPOU1711).
    void checkLinks() const {
        for (auto& p : links_) {
            auto& item = items_.at(p);
            auto& where = where_.at(p);
            std::string why, inOtherCase;
            if (fs::u8path(item.link).has_root_path() || item.link[0] == '/') {
                why = ", an absolute path, which may not exist on another Mac";
            } else if (std::string target = resolve(folderOf(p), item.link, &inOtherCase); target.empty() && !inOtherCase.empty()) {
                d_.error("KOMPOU1711", where, "the symbolic link " + item.source + " points to " + item.link + ", but the package has " +
                                                  installPath(inOtherCase) + ", in other upper and lower case",
                         "The link is broken on a disk that is case-sensitive. Make the link again with the name that is in the package.");
                continue;
            } else if (target.empty()) {
                why = ", which is not in the package of its feature";
            } else if (target == "." || p.compare(0, target.size() + 1, target + "/") == 0) {
                why = ", a folder that the link itself is in";
            }
            if (!why.empty())
                d_.error("KOMPOU1711", where, "the symbolic link " + item.source + " points to " + item.link + why,
                         "A package can have a link to something that it installs with it. Add what the link points to, leave the\n"
                         "link out (`exclude` of importDirectory), or give the file that it points to instead of the link.");
        }
    }

    /// Warns about files in the place of symbolic links (KOMPOU1715): the text files that Git writes instead of links, and
    /// the copies that other tools make.
    void checkLostLinks() const {
        for (auto& [p, item] : items_) {
            if (item.directory) {
                if (endsWith(p, ".framework/Versions/Current"))
                    d_.warning("KOMPOU1715", where_.at(p), installPath(p) + " is a folder, not the symbolic link that a framework has there",
                               "A tool copied the framework without its links: every file is in the package twice, and the signature of the\n"
                               "framework does not hold. Copy it again with its links (`cp -R`, `ditto`, `tar`; `zip -y`).");
                continue;
            }
            if (!item.link.empty() || item.size == 0 || item.size > 1023) continue;
            auto extension = extensionOf(p);
            if (extension != ".dylib" && extension != ".so" && p.find(".framework/") == std::string::npos) continue;
            auto text = firstBytes(item.source, size_t(item.size));
            if (text[0] == '/' || std::any_of(text.begin(), text.end(), [](char c) { return uint8_t(c) < 0x20; })) continue;
            auto target = resolve(folderOf(p), text, nullptr);
            if (target.empty() || target == p) continue;
            d_.warning("KOMPOU1715", where_.at(p), item.source + " is a text file that names " + installPath(target) + ": a symbolic link that Git wrote as text",
                       "Git does so when core.symlinks is off, the default on Windows without the developer mode. Turn both on and\n"
                       "check the files out again, or build the package on macOS or Linux.");
        }
    }

    std::vector<PayloadItem> items() const {
        std::vector<PayloadItem> out;
        for (auto& [p, item] : items_) out.push_back(item);
        std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return payloadPathLess(a.path, b.path); });
        return out;
    }

private:
    void add(const PayloadItem& item, const std::string& where) {
        items_.emplace(item.path, item);
        where_.emplace(item.path, where);
        bySpelling_.emplace(spellingKey(item.path), item.path);
        byCase_.emplace(caseKey(item.path), item.path);
    }

    void twice(const std::string& absolute, const std::string& where) {
        d_.error("KOMPOU4102", where, "two entries install to " + absolute,
                 "Install each file and folder once per package: change the directory or the name of one.");
    }

    /// Reports a path that is the same to a Mac as one that is there already, with another spelling.
    void checkSpelling(const std::string& path, const std::string& where) {
        auto it = byCase_.find(caseKey(path));
        if (it == byCase_.end() || it->second == path || folderOf(it->second) != folderOf(path)) return;  // else: the folder was reported
        d_.error("KOMPOU4102", where, "two entries install to " + installPath(it->second) + " and " + installPath(path) + ", " + kEqualNames,
                 std::string(kOneSpelling) + "Write the name in one way, or change the name of one.");
    }

    /// The entry that `relative`, a path from the folder `from`, leads to, through links; "" when there is none. `inOtherCase`
    /// gets the entry that there is when upper and lower case do not count.
    std::string resolve(const std::string& from, const std::string& relative, std::string* inOtherCase) const {
        std::vector<std::string> todo;  // the names still to follow, the next one last
        auto push = [&](const std::string& relative) {
            std::vector<std::string> names;
            for (size_t i = 0; i <= relative.size();) {
                size_t slash = std::min(relative.find('/', i), relative.size());
                if (slash > i) names.push_back(relative.substr(i, slash - i));
                i = slash + 1;
            }
            todo.insert(todo.end(), names.rbegin(), names.rend());
        };
        push(relative);
        std::string at = from;
        for (int links = 0; !todo.empty();) {
            std::string name = todo.back();
            todo.pop_back();
            if (name == ".") continue;
            if (name == "..") {
                if (at == ".") return {};
                at = at.substr(0, at.rfind('/'));
                continue;
            }
            const std::string next = at + "/" + name;
            auto it = items_.find(next);
            if (it == items_.end()) {
                if (auto same = bySpelling_.find(spellingKey(next)); same != bySpelling_.end()) {
                    it = items_.find(same->second);
                } else {
                    auto other = byCase_.find(caseKey(next));
                    if (inOtherCase && other != byCase_.end()) *inOtherCase = other->second;
                    return {};
                }
            }
            if (it->second.link.empty()) {
                if (!it->second.directory && !todo.empty()) return {};
                at = it->first;
                continue;
            }
            if (it->second.link[0] == '/' || ++links > 32) return {};  // 32: links in a circle (MAXSYMLINKS of macOS)
            push(it->second.link);
        }
        return at;
    }

    const std::set<std::string>& ownDirs_;
    Diagnostics& d_;
    std::map<std::string, PayloadItem> items_;
    std::map<std::string, std::string> where_;                   // path -> where it is declared
    std::map<std::u32string, std::string> bySpelling_, byCase_;  // the keys of pkg/Names.h -> path
    std::vector<std::string> links_;
    std::set<std::string> filesAsFolders_;  // reported
};

void forEach(std::vector<Choice>& choices, const std::function<void(Choice&)>& f) {
    for (auto& c : choices) {
        f(c);
        forEach(c.children, f);
    }
}

} // namespace

void followInstalled(std::vector<Choice>& features) {
    size_t visible = 0;
    forEach(features, [&](Choice& c) { visible += c.visible; });
    // The choices that can be another way than by default: those that the user can change, and the hidden ones that are not
    // selected (the command line can). A required or hidden feature that is new in this release is installed.
    forEach(features, [&](Choice& c) {
        c.followsInstalled = c.enabled && !c.packages.empty() && (c.visible || c.ofFeature ? visible > 1 : !c.selected);
    });
}

std::string linkTarget(const std::string& source) {
    std::error_code ec;
    auto path = fs::u8path(source);
    if (!fs::is_symlink(path, ec)) return {};
    auto target = fs::read_symlink(path, ec);
    return ec ? std::string() : target.generic_u8string();
}

uint32_t filePermissions(const std::string& b) {
    if (b.size() >= 2 && b[0] == '#' && b[1] == '!') return 0755;
    if (b.size() < 4) return 0644;
    uint32_t be = uint32_t(uint8_t(b[0])) << 24 | uint32_t(uint8_t(b[1])) << 16 | uint32_t(uint8_t(b[2])) << 8 | uint8_t(b[3]);
    switch (be) {
    case 0xFEEDFACE: case 0xFEEDFACF: case 0xCEFAEDFE: case 0xCFFAEDFE:  // Mach-O, 32 and 64 bits, either order
        return 0755;
    case 0xCAFEBABE: case 0xCAFEBABF: {  // universal: the number of slices is small, unlike a Java class's version
        if (b.size() < 8) return 0644;
        uint32_t n = uint32_t(uint8_t(b[4])) << 24 | uint32_t(uint8_t(b[5])) << 16 | uint32_t(uint8_t(b[6])) << 8 | uint8_t(b[7]);
        return n > 0 && n < 20 ? 0755 : 0644;
    }
    default:
        return 0644;
    }
}

std::string newerMessage(const ir::Package& pkg) {
    auto& upgrade = pkg.majorUpgrade;
    if (!upgrade.enabled || upgrade.allowDowngrades) return {};
    auto text = replaceAll(upgrade.downgradeErrorMessage, "[ProductName]", pkg.product.name);
    text = replaceAll(text, "[ProductVersion]", pkg.product.version);
    return replaceAll(text, "[Manufacturer]", pkg.product.manufacturer);
}

std::vector<Page> pages(const ir::Package& pkg) {
    auto& mac = pkg.macos.pkg;
    std::vector<Page> out;
    auto add = [&](const char* element, const std::string& key, const std::string& source, const char* name) {
        out.push_back({element, key, source, source.empty() ? std::string() : name + extensionOf(source)});
    };
    const std::string dot = mac.where + ".";
    add("welcome", dot + "welcome", mac.welcome, "welcome");
    add("readme", dot + "readme", mac.readme, "readme");
    if (mac.license.empty()) add("license", "ui.license", pkg.ui.license, "license");
    else add("license", dot + "license", mac.license, "license");
    add("conclusion", dot + "conclusion", mac.conclusion, "conclusion");
    add("background", dot + "background", mac.background, "background");
    add("background-darkAqua", dot + "background.dark", mac.backgroundDark, "background-dark");
    return out;
}

Product lower(const ir::Package& pkg, const Layout& layout, Diagnostics& d) {
    auto& mac = pkg.macos.pkg;
    Product p;
    p.title = pkg.product.name;
    p.identifier = mac.identifier;
    p.version = mac.version.empty() ? pkg.product.version : mac.version;
    p.localSystem = pkg.product.scope != ir::InstallScope::PerUser;
    p.currentUserHome = pkg.product.scope != ir::InstallScope::PerMachine;
    if (mac.hostArchitectures.empty()) p.hostArchitectures = "arm64,x86_64";
    for (auto& a : mac.hostArchitectures) p.hostArchitectures += (p.hostArchitectures.empty() ? "" : ",") + a;
    p.minimumSystemVersion = mac.minimumSystemVersion;
    p.generator = std::string("Kompou ") + KOMPOU_VERSION;

    p.newerMessage = newerMessage(pkg);
    p.backgroundAlignment = mac.backgroundAlignment;
    p.backgroundScaling = mac.backgroundScaling;
    for (auto& page : pages(pkg))
        if (!page.source.empty()) p.resources.push_back({page.element, page.source, page.resource, {}, {}});

    std::set<std::string> ownDirs;
    for (auto& dir : pkg.directories)
        if (auto it = layout.paths.find(dir.id); it != layout.paths.end()) ownDirs.insert(it->second);

    auto scriptsPackage = [&](const char* name, const std::string& script, bool pre) {
        ComponentPackage c;
        c.identifier = p.identifier + "." + name;
        c.fileName = std::string(name) + ".pkg";
        (pre ? c.preinstall : c.postinstall) = script;
        Choice choice;
        choice.id = c.identifier;
        choice.visible = false;
        choice.enabled = false;
        choice.packages.push_back(c.identifier);
        p.packages.push_back(std::move(c));
        p.choices.push_back(std::move(choice));
    };
    if (!mac.preinstall.empty()) scriptsPackage("preinstall", mac.preinstall, true);

    // A choice per feature, nested as the features are; a package per feature with components.
    std::map<std::string, std::vector<const ir::Feature*>> childrenOf;
    std::map<std::u32string, std::pair<PayloadItem, const ir::Feature*>> installed;  // by the key of pkg/Names.h, the first one
    for (auto& f : pkg.features) childrenOf[f.parent].push_back(&f);
    std::function<Choice(const ir::Feature&)> choiceOf = [&](const ir::Feature& f) {
        Choice c;
        c.id = p.identifier + "." + lower(f.id);
        c.title = f.title.empty() ? f.id : f.title;
        c.description = f.description;
        c.visible = f.display != "hidden";
        c.selected = f.level == 1;
        c.enabled = f.level != 0 && f.allowAbsent;

        PayloadBuilder payload(ownDirs, d);
        bool any = false;
        for (auto& comp : pkg.components) {
            if (std::find(comp.features.begin(), comp.features.end(), f.id) == comp.features.end()) continue;
            auto dir = layout.paths.find(comp.directory);
            if (dir == layout.paths.end()) continue;  // reported by pkg::check
            any = true;
            payload.directory(dir->second, comp.where + ".directory");
            for (auto& file : comp.files) {
                std::string name = file.name.empty() ? fs::u8path(file.source).filename().u8string() : file.name;
                payload.file(dir->second == "/" ? "/" + name : dir->second + "/" + name, file.source, file.where);
            }
            for (auto& cf : comp.createFolders)
                if (auto it = layout.paths.find(cf.directory); it != layout.paths.end()) payload.directory(it->second, cf.where);
        }
        if (any) {
            payload.checkLinks();
            payload.checkLostLinks();
            ComponentPackage cp;
            cp.identifier = packageIdentifier(mac, f.id);
            cp.fileName = f.id + ".pkg";
            cp.payload = payload.items();
            for (auto& item : cp.payload) {
                cp.installKBytes += (item.size + 4095) / 4096 * 4;
                auto [it, first] = installed.try_emplace(caseKey(item.path), item, &f);
                auto& [other, feature] = it->second;
                if (first || feature == &f) continue;  // in one package: reported above
                const std::string both = "features '" + feature->id + "' and '" + f.id + "' install ";
                std::string what;
                if (other.path != item.path) {
                    if (folderOf(other.path) == folderOf(item.path))
                        what = both + installPath(other.path) + " and " + installPath(item.path) + ", " + kEqualNames;
                } else if (other.directory != item.directory) {
                    what = both + "a file and a folder to " + installPath(item.path);
                } else if (!item.directory && other.source != item.source && (other.link != item.link || !sameContent(other.source, item.source))) {
                    what = both + "different files to " + installPath(item.path);
                }
                if (!what.empty())
                    d.warning("KOMPOU4107", payload.where(item.path), what,
                              (other.path != item.path ? std::string(kOneSpelling) : std::string()) +
                                  "With both features, the one that is installed last stays. Put it into one feature, or change the name of one.");
            }
            c.packages.push_back(cp.identifier);
            p.packages.push_back(std::move(cp));
        }
        for (auto* child : childrenOf[f.id]) c.children.push_back(choiceOf(*child));
        if (!c.packages.empty() && !c.children.empty()) {
            // Else macOS would not install this feature when none of the features below is selected.
            Choice files;
            files.id = c.id + "$files";  // no feature has a "$" in its id
            files.visible = false;
            files.enabled = c.enabled;
            files.selected = c.selected;
            files.packages.swap(c.packages);
            files.ofFeature = c.visible;
            std::function<void(const Choice&)> below = [&](const Choice& child) {
                if (!child.packages.empty()) files.neededBy.push_back(child.id);
                for (auto& next : child.children) below(next);
            };
            for (auto& child : c.children) below(child);
            c.children.insert(c.children.begin(), std::move(files));
        }
        return c;
    };
    for (auto* top : childrenOf[""]) p.choices.push_back(choiceOf(*top));

    // The features of earlier releases: the choices of what they became know their packages, and a hidden choice for each
    // removes it.
    std::function<Choice*(std::vector<Choice>&, const std::string&)> choiceWith = [&](std::vector<Choice>& choices, const std::string& package) {
        for (auto& c : choices) {
            if (!c.packages.empty() && c.packages[0] == package) return &c;
            if (auto* below = choiceWith(c.children, package)) return below;
        }
        return static_cast<Choice*>(nullptr);
    };
    p.sharedFolders = sharedFolders(mac.installLocations);
    followInstalled(p.choices);
    // What removes a package that is installed when the user clears one of the features `of`.
    std::vector<ComponentPackage> leftOutPackages;
    std::vector<Choice> leftOutChoices;
    auto leftOut = [&](const std::string& package, const std::string& feature, const std::vector<std::string>& of) {
        ComponentPackage c;
        c.identifier = package + "-leftout";
        c.fileName = feature + "-leftout.pkg";  // no feature has a "-" in its id
        c.preinstallData = leftOutScript(p, package);
        Choice choice;
        choice.id = p.identifier + ".leftout$" + std::to_string(leftOutChoices.size() + 1);
        choice.visible = false;
        choice.enabled = false;
        choice.selected = false;
        choice.packages.push_back(c.identifier);
        choice.leftOut = package;
        choice.leftOutOf = of;
        leftOutPackages.push_back(std::move(c));
        leftOutChoices.push_back(std::move(choice));
    };
    forEach(p.choices, [&](Choice& c) {
        if (!c.followsInstalled) return;
        for (auto& cp : p.packages)
            if (cp.identifier == c.packages[0]) leftOut(cp.identifier, cp.fileName.substr(0, cp.fileName.size() - 4), {c.id});
    });
    size_t number = 0;
    for (auto& previous : mac.previousFeatures) {
        ComponentPackage c;
        c.previous = packageIdentifier(mac, previous.id);
        c.identifier = c.previous + "-previous";
        c.fileName = previous.id + "-previous.pkg";  // no feature has a "-" in its id
        Choice choice;
        // Not named after the feature: JavaScript cannot tell "a.b" from "a-b", and an old id cannot be changed any more.
        choice.id = p.identifier + ".previous$" + std::to_string(++number);
        choice.visible = false;
        choice.enabled = false;
        choice.selected = previous.features.empty();
        choice.packages.push_back(c.identifier);
        bool clearable = false, selected = true;  // by the user; in an upgrade without any choice
        for (auto& id : previous.features) {
            auto* now = choiceWith(p.choices, packageIdentifier(mac, id));
            if (!now) continue;  // reported by pkg::check
            now->previous.push_back(c.previous);
            choice.selectedWithAll.push_back(now->id);
            clearable = clearable || now->followsInstalled;
            selected = selected && (now->followsInstalled || now->selected);
        }
        if (clearable && selected) leftOut(c.previous, previous.id, choice.selectedWithAll);
        p.packages.push_back(std::move(c));
        p.choices.push_back(std::move(choice));
    }
    // Before the files: the features that stay put back those that they have too.
    const auto first = mac.preinstall.empty() ? 0 : 1;
    p.packages.insert(p.packages.begin() + first, std::make_move_iterator(leftOutPackages.begin()), std::make_move_iterator(leftOutPackages.end()));
    p.choices.insert(p.choices.begin() + first, std::make_move_iterator(leftOutChoices.begin()), std::make_move_iterator(leftOutChoices.end()));

    if (!mac.postinstall.empty()) scriptsPackage("postinstall", mac.postinstall, false);
    return p;
}

} // namespace kompou::pkg
