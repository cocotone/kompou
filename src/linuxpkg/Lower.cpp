#include "linuxpkg/Lower.h"

#include "core/Text.h"
#include "linuxpkg/Elf.h"
#include "linuxpkg/Folders.h"
#include "linuxpkg/Rpm.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

std::string parentOf(const std::string& path) {
    auto slash = path.rfind('/');
    return slash == 0 || slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string nameOf(const std::string& path) { return path.substr(path.rfind('/') + 1); }

std::string readAll(const std::string& path) {
    if (path.empty()) return {};
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

const char* platformName(ir::Platform p) { return p == ir::Platform::X86 ? "x86" : p == ir::Platform::Arm64 ? "arm64" : "x64"; }
uint16_t machineOf(ir::Platform p) { return p == ir::Platform::X86 ? kElf386 : p == ir::Platform::Arm64 ? kElfArm64 : kElfX64; }

class Contents {
public:
    Contents(const std::string& target, Diagnostics& d) : target_(target), maxFileSize_(target == "rpm" ? kMaxRpmFileSize : kMaxFileSize), d_(d) {}

    void directory(const std::string& path, const std::string& where) {
        for (std::string p = path; !p.empty(); p = parentOf(p)) {
            auto [it, added] = items_.try_emplace(p);
            if (!added) {
                if (!it->second.directory) twice(p, where);
                return;
            }
            it->second.path = p;
            it->second.directory = true;
            it->second.mode = 0755;
            where_[p] = where;
        }
    }

    void file(const std::string& path, const std::string& source, const std::string& where) {
        std::error_code ec;
        const auto from = fs::u8path(source);
        Item item;
        item.path = path;
        item.source = source;
        if (fs::is_symlink(from, ec)) {
            item.link = fs::read_symlink(from, ec).generic_u8string();
            item.mode = 0777;
        } else {
            item.size = uint64_t(fs::file_size(from, ec));
            if (!ec && item.size > maxFileSize_) {
                d_.error("KOMPOU4201", where, source + " is " + std::to_string((maxFileSize_ + 1) >> 30) + " GiB or larger, which " + aPackage(target_) + " cannot carry",
                         "Split the file, or ship it another way (a download on first start).");
                return;
            }
        }
        if (ec) return;  // reported by linuxpkg::check
        if (auto it = items_.find(path); it != items_.end()) {
            if (it->second.directory || it->second.source != source) twice(path, where);
            return;
        }
        if (item.link.empty()) read(item, where);
        add(item, where);
    }

    void link(const std::string& path, const std::string& to, const std::string& where) {
        if (items_.count(path)) return twice(path, where);
        Item item;
        item.path = path;
        item.link = to;
        item.mode = 0777;
        add(item, where);
    }

    /// Reports the links that do not lead to something in the package (KOMPOU1810).
    void checkLinks() const {
        for (auto& [path, item] : items_)
            if (!item.link.empty() && !resolve(item))
                d_.error("KOMPOU1810", where_.at(path), "the symbolic link " + path + " leads to " + item.link + ", which is not in the package",
                         "Give the path of a file or folder that this package installs, in the same upper and lower case, or leave\n"
                         "the link out (`exclude` of importDirectory).");
    }

    /// Reports what an .rpm has in /usr/sbin and in /usr/bin under one name (KOMPOU1818): Fedora 42 made the first a link to the second.
    void checkSbin() const {
        if (target_ != "rpm") return;
        for (const std::string top : {"/usr/", "/usr/local/"})
            for (auto it = items_.lower_bound(top + "sbin/"); it != items_.end() && startsWith(it->first, top + "sbin/"); ++it) {
                const auto other = items_.find(top + "bin/" + it->first.substr(top.size() + 5));
                if (other == items_.end() || (it->second.directory && other->second.directory)) continue;
                d_.warning("KOMPOU1818", where_.at(it->first), "the package has both " + it->first + " and " + other->first + ", which Fedora 42 and later refuse to install",
                           top + "sbin is a link to bin there, so the two are one file. Install one of them, or build a package of its own\n"
                           "for these systems (docs/linux.md#folders).");
            }
    }

    void config(const std::vector<std::string>& paths, const std::string& where) {
        for (auto& [path, item] : items_) item.config = path.rfind("/etc/", 0) == 0 && !item.directory && item.link.empty();
        for (size_t i = 0; i < paths.size(); ++i) {
            auto it = items_.find(paths[i]);
            if (it != items_.end() && !it->second.directory && it->second.link.empty()) it->second.config = true;
            else
                d_.error("KOMPOU1811", where + "[" + std::to_string(i) + "]", "'" + paths[i] + "' is not a file of the package",
                         "Give the installed path of a file, e.g. \"/opt/example/settings.conf\". Files below /etc are\n"
                         "configuration files without being listed.");
        }
    }

    /// The permissions of linux.modes, in place of those that the content gives.
    void modes(const std::vector<std::pair<std::string, std::string>>& modes, const std::string& where) {
        for (auto& [path, mode] : modes) {
            auto it = items_.find(path);
            const bool there = it != items_.end() && it->second.link.empty();
            if (there && !(it->second.directory && isSystemFolder(path, target_))) it->second.mode = parseMode(mode).value_or(it->second.mode);
            else
                d_.error("KOMPOU1820", where + "." + path, there ? "'" + path + "' is a folder of the system" : "'" + path + "' is not a file or folder of the package",
                         there ? "Its permissions are for the system to choose. Give those of a folder of your own."
                               : "Give the installed path of a file or folder, e.g. \"/etc/example/secret.conf\". A link has no permissions: give the\n"
                                 "path of what it leads to.");
        }
    }

    /// What the ELF files say (KOMPOU1814, and for a .deb KOMPOU1815). Returns Product::libraries.
    std::vector<std::string> checkPrograms(ir::Platform platform, const ir::LinuxDeb& deb) const {
        for (auto& [path, elf] : programs_)
            if (elf.machine != machineOf(platform))
                d_.warning("KOMPOU1814", where_.at(path), items_.at(path).source + " is not for " + platformName(platform) + ", the processor of the package",
                           "Set product.platform to the processor that the programs are built for (\"x64\", the default, or \"arm64\"),\n"
                           "or install the files that are built for " + std::string(platformName(platform)) + ".");
        std::set<std::string> own, needed;
        for (auto& [path, elf] : programs_) own.insert({elf.soname, nameOf(path)});
        for (auto& [path, elf] : programs_)
            for (auto& n : elf.needed)
                if (!own.count(n)) needed.insert(n);
        const std::string dependsKey = deb.where + ".depends";
        if (target_ == "deb" && deb.depends.empty() && !needed.empty())
            d_.warning("KOMPOU1815", dependsKey, "the programs of the package load " + join({needed.begin(), needed.end()}, ", ") + ", and " + dependsKey + " is empty",
                   "Name the packages that have these libraries, so that installing the .deb installs them too, e.g.\n"
                   "depends: [\"libc6 (>= 2.35)\"]. `dpkg -S <library>` on the oldest system you support finds them (docs/linux.md#dependencies).");
        std::set<std::string> names;
        for (auto& [path, elf] : programs_) {
            if (elf.machine != machineOf(platform)) continue;
            auto add = [&, wide = elf.wide](const std::string& library, const std::string& version) {
                // Shared libraries and the dynamic linker, as rpmbuild takes them: a plug-in that is linked is none.
                if (own.count(library) || library.find(".so") == std::string::npos || (library.rfind("lib", 0) != 0 && library.rfind("ld", 0) != 0)) return;
                names.insert(wide ? library + "(" + version + ")(64bit)" : version.empty() ? library : library + "(" + version + ")");
            };
            for (auto& n : elf.needed) add(n, "");
            for (auto& [library, version] : elf.versions) add(library, version);
        }
        return {names.begin(), names.end()};
    }

    std::vector<std::string> units() const {
        std::vector<std::string> out;
        for (auto& [path, item] : items_)
            if (!item.directory && item.link.empty() && parentOf(path) == kSystemUnitFolder && isManagedUnit(nameOf(path), readAll(item.source)))
                out.push_back(nameOf(path));
        return out;
    }

    std::vector<Item> items() const {
        std::vector<Item> out;
        for (auto& [path, item] : items_) out.push_back(item);
        return out;
    }

private:
    void add(const Item& item, const std::string& where) {
        directory(parentOf(item.path), where);
        items_[item.path] = item;
        where_[item.path] = where;
    }

    /// The permissions of a file, from how it starts, and its ELF header.
    void read(Item& item, const std::string& where) {
        std::ifstream in(fs::u8path(item.source), std::ios::binary);
        std::string start(64, '\0');
        in.read(start.data(), std::streamsize(start.size()));
        start.resize(size_t(in.gcount()));
        item.mode = filePermissions(start);
        if (auto elf = readElf(in)) {
            programs_[item.path] = *elf;
            where_[item.path] = where;
        }
    }

    void twice(const std::string& path, const std::string& where) {
        d_.error("KOMPOU4202", where, "two entries install to " + path, "Install each file and folder once: change the directory or the name of one.");
    }

    /// Whether `item`, a link, leads to an entry of the package, through other links.
    bool resolve(const Item& item) const {
        return !followInPackage(item.path, item.link, [&](const std::string& path) {
            auto it = items_.find(path);
            return it == items_.end() ? nullptr : &it->second.link;
        }).empty();
    }

    std::string target_;
    uint64_t maxFileSize_;
    Diagnostics& d_;
    std::map<std::string, Item> items_;
    std::map<std::string, std::string> where_;  // path -> where it is declared
    std::map<std::string, Elf> programs_;
};

} // namespace

std::string fullVersion(const Product& p) {
    return (p.epoch ? std::to_string(p.epoch) + ":" : "") + p.version + (p.revision.empty() ? "" : "-" + p.revision);
}

void setFullVersion(Product& p, const std::string& text) {
    const auto colon = text.find(':');
    p.epoch = 0;
    if (colon != std::string::npos) {
        const auto number = text.substr(0, colon);
        const bool valid = !number.empty() && number.size() <= 10 && number.find_first_not_of("0123456789") == std::string::npos;
        p.epoch = valid ? std::stoll(number) : -1;
        if (p.epoch > kMaxEpoch) p.epoch = -1;
    }
    p.version = colon == std::string::npos ? text : text.substr(colon + 1);
    p.revision.clear();
    if (const auto dash = p.version.rfind('-'); dash != std::string::npos) {
        p.revision = p.version.substr(dash + 1);
        p.version.resize(dash);
    }
}

uint32_t filePermissions(const std::string& start) {
    return startsWith(start, "#!") || isElf(start) ? 0755 : 0644;
}

std::string followInPackage(const std::string& path, const std::string& link, const std::function<const std::string*(const std::string&)>& linkAt) {
    std::vector<std::string> todo;  // the names still to follow, the next one last
    std::string at = parentOf(path);
    auto follow = [&](const std::string& target) {
        if (startsWith(target, "/")) at.clear();
        auto names = split(target, '/');
        todo.insert(todo.end(), names.rbegin(), names.rend());
    };
    follow(link);
    for (int links = 0; !todo.empty();) {
        auto name = todo.back();
        todo.pop_back();
        if (name.empty() || name == ".") continue;
        if (name == "..") {
            at = parentOf(at);
            continue;
        }
        const std::string* next = linkAt(at + "/" + name);
        if (!next) return {};
        if (next->empty()) at += "/" + name;
        else if (++links > 40) return {};  // links in a circle (MAXSYMLINKS of Linux)
        else follow(*next);
    }
    return at;
}

bool isManagedUnit(const std::string& name, const std::string& text) {
    static const char* const kinds[] = {".service", ".socket", ".timer", ".path"};
    if (name.find('@') != std::string::npos || std::none_of(std::begin(kinds), std::end(kinds), [&](auto* k) { return endsWith(name, k); })) return false;
    // The name goes into the scripts of the package.
    if (!std::all_of(name.begin(), name.end(), [](char c) {
            return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '-' || c == '_' || c == '.' || c == ':';
        }))
        return false;
    for (auto& line : split(text, '\n'))
        if (line.rfind("[Install]", 0) == 0) return true;
    return false;
}

Product lower(const ir::Package& pkg, const Layout& layout, const std::string& target, Diagnostics& d) {
    auto& l = pkg.linuxExtras;
    Product p;
    p.name = l.packageName;
    p.version = l.version.empty() ? pkg.product.version : l.version;
    p.epoch = l.epoch;
    p.revision = l.revision;
    p.vendor = pkg.product.manufacturer;
    p.maintainer = l.maintainer;
    p.summary = !l.summary.empty() ? l.summary : !pkg.product.description.empty() ? pkg.product.description : pkg.product.name;
    p.summary = p.summary.substr(0, p.summary.find_first_of("\r\n"));
    p.homepage = l.homepage;
    p.description = replaceAll(l.description, "\r\n", "\n");
    p.platform = pkg.product.platform;
    p.deb = l.deb;
    p.rpm = l.rpm;
    p.preinstall = readAll(l.preinstall);
    p.postinstall = readAll(l.postinstall);
    p.preremove = readAll(l.preremove);
    p.postremove = readAll(l.postremove);

    Contents contents(target, d);
    for (auto& c : pkg.components) {
        auto dir = layout.paths.find(c.directory);
        if (dir == layout.paths.end()) continue;  // reported by linuxpkg::check
        contents.directory(dir->second, c.where + ".directory");
        for (auto& f : c.files)
            contents.file(dir->second + "/" + (f.name.empty() ? fs::u8path(f.source).filename().u8string() : f.name), f.source, f.where);
        for (auto& cf : c.createFolders)
            if (auto it = layout.paths.find(cf.directory); it != layout.paths.end()) contents.directory(it->second, cf.where);
    }
    for (auto& [link, to] : l.links) contents.link(link, to, l.where + ".links." + link);
    contents.checkLinks();
    contents.checkSbin();
    contents.config(l.configFiles, l.where + ".configFiles");
    contents.modes(l.modes, l.where + ".modes");
    p.libraries = contents.checkPrograms(p.platform, l.deb);
    p.units = contents.units();
    p.items = contents.items();
    return p;
}

} // namespace kompou::linuxpkg
