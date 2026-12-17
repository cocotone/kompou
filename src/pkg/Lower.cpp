#include "pkg/Lower.h"

#include "pkg/Bom.h"
#include "pkg/Cpio.h"
#include "pkg/Uninstaller.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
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

    void directory(const std::string& absolute) {
        for (std::string abs = absolute;; abs = parentOf(abs)) {
            std::string p = payloadPath(abs);
            if (items_.count(p)) return;
            PayloadItem item;
            item.path = p;
            item.directory = true;
            item.gid = kWheel;
            item.mode = kDir | 0755;
            if (abs == "/Applications" && !ownDirs_.count(abs)) {
                item.mode = kDir | 0775;
                item.gid = kAdmin;
            }
            items_.emplace(p, item);
            if (abs == "/") return;
        }
    }

    void file(const std::string& absolute, const std::string& source, const std::string& where) {
        std::string p = payloadPath(absolute);
        std::error_code ec;
        std::string link = linkTarget(source);
        uint64_t size = link.empty() ? uint64_t(fs::file_size(fs::u8path(source), ec)) : link.size();
        if (ec) return;  // reported by pkg::check
        if (size > kBomMaxFileSize) {
            d_.error("KOMPOU4101", where, source + " is 4 GiB or larger, which a .pkg cannot carry",
                     "Split the file, or ship it another way (a download on first start).");
            return;
        }
        if (auto it = items_.find(p); it != items_.end()) {
            if (it->second.directory || it->second.source != source)
                d_.error("KOMPOU4102", where, "two entries install to " + absolute,
                         "Install each file and folder once per package: change the directory or the name of one.");
            return;
        }
        directory(parentOf(absolute));
        PayloadItem item;
        item.path = p;
        item.source = source;
        item.size = size;
        item.gid = kWheel;
        item.mode = link.empty() ? kReg | filePermissions(firstBytes(source, 8)) : kLinkMode;
        item.link = link;
        items_.emplace(p, item);
        if (!link.empty()) links_.emplace_back(p, where);
    }

    /// Reports the symbolic links that do not lead to something in the package (KOMPOU1711).
    void checkLinks() const {
        for (auto& [p, where] : links_) {
            auto& item = items_.at(p);
            std::string why;
            if (fs::u8path(item.link).has_root_path() || item.link[0] == '/') {
                why = ", an absolute path, which may not exist on another Mac";
            } else if (std::string target = resolve(p); target.empty()) {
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

    std::vector<PayloadItem> items() const {
        std::vector<PayloadItem> out;
        for (auto& [p, item] : items_) out.push_back(item);
        std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return payloadPathLess(a.path, b.path); });
        return out;
    }

private:
    /// The entry that the link `path` leads to, through other links; "" when there is none.
    std::string resolve(const std::string& path) const {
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
        push(path);
        std::string at = ".";
        for (int links = 0; !todo.empty();) {
            std::string name = todo.back();
            todo.pop_back();
            if (name == ".") continue;
            if (name == "..") {
                if (at == ".") return {};
                at = at.substr(0, at.rfind('/'));
                continue;
            }
            auto it = items_.find(at + "/" + name);
            if (it == items_.end()) return {};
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
    std::vector<std::pair<std::string, std::string>> links_;  // path, where it is declared
};

} // namespace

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

    const std::pair<const char*, std::string> pages[] = {{"welcome", mac.welcome},
                                                         {"readme", mac.readme},
                                                         {"license", mac.license.empty() ? pkg.ui.license : mac.license},
                                                         {"conclusion", mac.conclusion},
                                                         {"background", mac.background}};
    for (auto& [element, source] : pages)
        if (!source.empty()) p.resources.push_back({element, source, std::string(element) + extensionOf(source)});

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
            payload.directory(dir->second);
            for (auto& file : comp.files) {
                std::string name = file.name.empty() ? fs::u8path(file.source).filename().u8string() : file.name;
                payload.file(dir->second == "/" ? "/" + name : dir->second + "/" + name, file.source, file.where);
            }
            for (auto& cf : comp.createFolders)
                if (auto it = layout.paths.find(cf.directory); it != layout.paths.end()) payload.directory(it->second);
        }
        if (any) {
            payload.checkLinks();
            ComponentPackage cp;
            cp.identifier = c.id;
            cp.fileName = f.id + ".pkg";
            cp.payload = payload.items();
            for (auto& item : cp.payload) cp.installKBytes += (item.size + 4095) / 4096 * 4;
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
    if (!mac.previousFeatures.empty()) p.sharedFolders = sharedFolders(mac.installLocations);
    size_t number = 0;
    for (auto& previous : mac.previousFeatures) {
        ComponentPackage c;
        c.previous = p.identifier + "." + lower(previous.id);
        c.identifier = c.previous + "-previous";
        c.fileName = previous.id + "-previous.pkg";  // no feature has a "-" in its id
        Choice choice;
        // Not named after the feature: JavaScript cannot tell "a.b" from "a-b", and an old id cannot be changed any more.
        choice.id = p.identifier + ".previous$" + std::to_string(++number);
        choice.visible = false;
        choice.enabled = false;
        choice.selected = previous.features.empty();
        choice.packages.push_back(c.identifier);
        for (auto& id : previous.features) {
            auto* now = choiceWith(p.choices, p.identifier + "." + lower(id));
            if (!now) continue;  // reported by pkg::check
            now->previous.push_back(c.previous);
            choice.selectedWithAll.push_back(now->id);
        }
        p.packages.push_back(std::move(c));
        p.choices.push_back(std::move(choice));
    }

    if (!mac.postinstall.empty()) scriptsPackage("postinstall", mac.postinstall, false);
    return p;
}

} // namespace kompou::pkg
