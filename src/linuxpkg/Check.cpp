#include "linuxpkg/Check.h"

#include "core/Text.h"
#include "ir/WindowsOnly.h"
#include "linuxpkg/Folders.h"
#include "msi/Lower.h"
#include "pkg/Folders.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>
#include <vector>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

bool isDigit(char c) { return c >= '0' && c <= '9'; }
bool isLower(char c) { return c >= 'a' && c <= 'z'; }
bool isUpper(char c) { return c >= 'A' && c <= 'Z'; }

bool hasControlCharacter(const std::string& s) {
    return std::any_of(s.begin(), s.end(), [](char c) { return static_cast<unsigned char>(c) < 0x20 || c == 0x7F; });
}

/// A folder name Linux accepts, "." for the parent itself.
bool isFolderName(const std::string& n) {
    return !n.empty() && n != ".." && n.size() <= 255 && n.find('/') == std::string::npos && !hasControlCharacter(n);
}

std::string trimmed(const std::string& s) {
    auto from = s.find_first_not_of(' '), to = s.find_last_not_of(' ');
    return from == std::string::npos ? std::string() : s.substr(from, to - from + 1);
}

class Checker {
public:
    Checker(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d) : pkg_(pkg), target_(target), out_(out), d_(d) {}

    void run() {
        linuxSection();
        if (target_ == "deb") debSection();
        if (target_ == "rpm") rpmSection();
        directories();
        features();
        components();
        windowsOnly(ir::windowsOnly(pkg_));
    }

private:
    const ir::Package& pkg_;
    std::string target_;
    Layout& out_;
    Diagnostics& d_;
    std::map<std::string, const ir::Directory*> dirs_;

    /// KOMPOU1805: declarations that only Windows Installer knows.
    void windowsOnly(const std::vector<ir::WindowsOnly>& declarations) {
        for (auto& x : declarations)
            d_.error("KOMPOU1805", x.where, "`" + x.key + "` (" + x.what + ") is Windows-only",
                     "A ." + target_ + " cannot install it. Choose per target what to install, e.g.\n" + x.key +
                         ": target() === \"msi\" ? ... : undefined (docs/linux.md).");
    }

    /// KOMPOU1806: a declaration that the Linux targets do not support.
    void unsupported(const std::string& where, const std::string& key, const std::string& what) {
        d_.error("KOMPOU1806", where, "`" + key + "` (" + what + ") is not supported for " + aPackage(target_),
                 "Leave it out of the Linux build: " + key + ": target() === \"msi\" ? ... : undefined (docs/linux.md).");
    }

    void linuxSection() {
        auto& l = pkg_.linuxExtras;
        if (l.packageName.empty())
            d_.error("KOMPOU1800", l.where + ".packageName", aPackage(target_) + " needs linux.packageName",
                     "Add linux: { packageName: \"example-product\" }: the name that apt or dnf knows the product by.\n"
                     "Never change it afterwards: a package with another name is another product and does not replace this one.");
        else if (!isPackageName(l.packageName))
            d_.error("KOMPOU1801", l.where + ".packageName", "'" + l.packageName + "' is not a package name",
                     "Use two or more lowercase letters, digits, \"+\", \"-\" and \".\", with a letter or digit first, e.g. \"example-synth\".");
        auto& version = l.version.empty() ? pkg_.product.version : l.version;
        if (!isVersion(version))
            d_.error("KOMPOU1802", l.version.empty() ? "product.version" : l.where + ".version", "'" + version + "' is not a version for a Linux package",
                     "Start with a digit and use letters, digits, \".\", \"+\" and \"~\", e.g. \"1.2.3\". \"~\" sorts before the\n"
                     "release: \"2.0.0~beta1\" is older than \"2.0.0\".");
        if (l.epoch < 0 || l.epoch > kMaxEpoch)
            d_.error("KOMPOU1819", l.where + ".epoch", std::to_string(l.epoch) + " is not an epoch", "Use a whole number from 0 (none) to " + std::to_string(kMaxEpoch) + ".");
        if (!l.revision.empty() && !isRevision(l.revision, target_))
            d_.error("KOMPOU1819", l.where + ".revision", "'" + l.revision + "' is not a revision for " + aPackage(target_),
                     "Use letters, digits, \".\", \"+\" and \"~\", and in an .rpm also \"_\" and \"^\", e.g. \"2\". The version goes into linux.version.");
        if (!isMaintainer(l.maintainer))
            d_.error("KOMPOU1803", l.where + ".maintainer",
                     l.maintainer.empty() ? aPackage(target_) + " needs linux.maintainer" : "'" + l.maintainer + "' is not a maintainer",
                     "Give a name and an address that users can write to: \"Example, Inc. <support@example.com>\".");
        if (pkg_.product.scope == ir::InstallScope::PerUser)
            d_.error("KOMPOU1807", "product.scope", aPackage(target_) + " installs for the whole computer, not for one user",
                     "Set product.scope to \"perMachine\" (the default) or \"perUserOrMachine\" for the Linux build.");
        for (auto& [key, value] : {std::pair<const char*, const std::string&>{"summary", l.summary}, {"homepage", l.homepage}})
            if (hasControlCharacter(value))
                d_.error("KOMPOU1816", l.where + "." + key, "linux." + std::string(key) + " has a line break or a control character",
                         "Write it on one line; longer texts go into linux.description.");
        for (auto& [link, to] : l.links)
            for (auto& path : {link, to})
                if (!isInstallPath(path))
                    d_.error("KOMPOU1810", l.where + ".links." + link, "'" + path + "' is not an absolute path",
                             "Give the link and what it leads to as installed paths: { \"/usr/bin/example\": \"/opt/example/bin/example\" }.");
        for (auto& [path, mode] : l.modes)
            if (!parseMode(mode))
                d_.error("KOMPOU1820", l.where + ".modes." + path, "'" + mode + "' are no permissions",
                         "Give them as octal digits, e.g. \"0600\" for a file that only root can read, or \"0750\" for a folder.");
        script("preinstall", l.preinstall);
        script("postinstall", l.postinstall);
        script("preremove", l.preremove);
        script("postremove", l.postremove);
    }

    /// A script of the definition: there, for /bin/sh, with the line endings of Linux.
    void script(const std::string& key, const std::string& path) {
        if (path.empty()) return;
        const auto where = pkg_.linuxExtras.where + "." + key;
        std::error_code ec;
        if (!fs::is_regular_file(fs::u8path(path), ec)) {
            d_.error("KOMPOU1808", where, "file not found: " + path, "Check the path; it is relative to installer.ts.");
            return;
        }
        std::ifstream in(fs::u8path(path), std::ios::binary);
        const std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (text.find("\r\n") != std::string::npos)
            d_.error("KOMPOU1809", where, path + " has Windows line endings (CRLF), which the shell of Linux cannot run",
                     "Save the script with LF line endings. In a Git checkout on Windows, keep them with a line\n"
                     "such as `linux/scripts/* text eol=lf` in .gitattributes.");
        else if (text.rfind("#!/bin/sh\n", 0) != 0 && text.rfind("#!/bin/sh ", 0) != 0)
            d_.error("KOMPOU1809", where, path + " is not a script for /bin/sh",
                     "Start it with the line #!/bin/sh. Kompou puts it into the scripts of the package, which run with this shell.");
    }

    void debSection() {
        auto& deb = pkg_.linuxExtras.deb;
        const std::pair<const char*, const std::vector<std::string>&> lists[] = {
            {"depends", deb.depends}, {"recommends", deb.recommends}, {"conflicts", deb.conflicts}, {"replaces", deb.replaces}};
        for (auto& [key, relations] : lists)
            for (size_t i = 0; i < relations.size(); ++i)
                if (!isDebRelation(relations[i]))
                    d_.error("KOMPOU1812", deb.where + "." + key + "[" + std::to_string(i) + "]", "'" + relations[i] + "' does not name a package of Debian",
                             "Give one package per entry, with a version when it matters and alternatives after \"|\", e.g.\n"
                             "\"libgtk-3-0t64 (>= 3.24) | libgtk-3-0 (>= 3.24)\".");
        if (deb.section.find_first_not_of("abcdefghijklmnopqrstuvwxyz0123456789-/") != std::string::npos)
            d_.error("KOMPOU1816", deb.where + ".section", "'" + deb.section + "' is not a section of Debian", "Use a section such as \"sound\", \"utils\" or \"devel\".");
    }

    void rpmSection() {
        auto& rpm = pkg_.linuxExtras.rpm;
        if (rpm.license.empty())
            d_.error("KOMPOU1817", rpm.where + ".license", "an .rpm needs linux.rpm.license",
                     "Name the license of the product as an SPDX expression, e.g. rpm: { license: \"MIT\" }, or\n"
                     "\"LicenseRef-Proprietary\" for a product that is not open source.");
        else if (hasControlCharacter(rpm.license))
            d_.error("KOMPOU1816", rpm.where + ".license", "linux.rpm.license has a line break or a control character", "Write it on one line, e.g. \"MIT\".");
        const std::pair<const char*, const std::vector<std::string>&> lists[] = {
            {"requires", rpm.requires_}, {"recommends", rpm.recommends}, {"conflicts", rpm.conflicts}, {"obsoletes", rpm.obsoletes}};
        for (auto& [key, relations] : lists)
            for (size_t i = 0; i < relations.size(); ++i) {
                auto parsed = parseRpmRelation(relations[i]);
                // Only a name can become obsolete.
                if (!parsed || (parsed->name[0] == '(' && &relations == &rpm.obsoletes))
                    d_.error("KOMPOU1812", rpm.where + "." + key + "[" + std::to_string(i) + "]", "'" + relations[i] + "' does not name a package for rpm",
                             "Give one package per entry, with a version when it matters, e.g. \"gtk3 >= 3.24\"; alternatives go in\n"
                             "parentheses: \"(libnotify or libnotify4)\".");
            }
    }

    /// Whether `id` is a standard folder of another system.
    static bool foreignFolder(const std::string& id) { return msi::isStandardDirectory(id) || pkg::findMacFolder(id); }

    /// Reports a folder of another system used where a Linux folder is needed (KOMPOU1804).
    void reportForeignFolder(const std::string& where, const std::string& id) {
        d_.error("KOMPOU1804", where, "'" + id + "' is a folder of " + (pkg::findMacFolder(id) ? "macOS" : "Windows") + ", which " + aPackage(target_) + " cannot install into",
                 "Use a Linux folder (LinuxOptFolder, LinuxApplicationsFolder, ...; docs/linux.md#folders), chosen per target:\n"
                 "parent: target() === \"" + target_ + "\" ? \"LinuxOptFolder\" : \"ProgramFiles64Folder\".");
    }

    void directories() {
        for (auto& dir : pkg_.directories) dirs_.emplace(dir.id, &dir);
        std::set<std::string> broken;
        for (auto& dir : pkg_.directories) {
            size_t before = d_.items.size();
            if (findLinuxFolder(dir.id))
                d_.error("KOMPOU1011", dir.where, "'" + dir.id + "' is a Linux folder and cannot be redefined", "Give your directory another id.");
            else if (foreignFolder(dir.parent))
                reportForeignFolder(dir.where + ".parent", dir.parent);
            else if (!dirs_.count(dir.parent) && !findLinuxFolder(dir.parent))
                d_.error("KOMPOU1013", dir.where, "parent '" + dir.parent + "' of directory '" + dir.id + "' does not exist",
                         "Use another directory id or a Linux folder such as LinuxOptFolder.");
            if (!isFolderName(dir.name))
                d_.error("KOMPOU1015", dir.where, "directory name '" + dir.name + "' is not a valid folder name",
                         "Use a non-empty name without / (\".\" means the parent folder itself).");
            if (d_.items.size() > before) broken.insert(dir.id);
        }
        // Paths, from the Linux folders down; a cycle is reported once.
        std::function<std::string(const std::string&, std::set<std::string>&)> pathOf = [&](const std::string& id, std::set<std::string>& seen) -> std::string {
            if (auto p = out_.paths.find(id); p != out_.paths.end()) return p->second;
            if (auto folder = findLinuxFolder(id)) return out_.paths[id] = folderPath(*folder, target_, pkg_.product.platform);
            auto it = dirs_.find(id);
            if (it == dirs_.end() || broken.count(id)) return {};
            std::string parent;
            if (!seen.insert(id).second)
                d_.error("KOMPOU1014", it->second->where, "directory '" + id + "' is its own ancestor", "Break the cycle in the `parent` chain.");
            else
                parent = pathOf(it->second->parent, seen);
            if (parent.empty()) {
                broken.insert(id);
                return {};
            }
            return out_.paths[id] = it->second->name == "." ? parent : parent + "/" + it->second->name;
        };
        for (auto& dir : pkg_.directories) {
            std::set<std::string> seen;
            pathOf(dir.id, seen);
        }
    }

    /// Where a component or an entry of it goes: a directory of yours or a Linux folder.
    void folder(const std::string& id, const std::string& where, const char* missingCode, const std::string& what) {
        if (foreignFolder(id)) reportForeignFolder(where, id);
        else if (auto f = findLinuxFolder(id)) out_.paths.emplace(id, folderPath(*f, target_, pkg_.product.platform));
        else if (!dirs_.count(id))
            d_.error(missingCode, where, what + " '" + id + "' does not exist",
                     "Use one of your directories or a Linux folder such as LinuxOptFolder (docs/linux.md#folders).");
    }

    void features() {
        std::set<std::string> ids;
        for (auto& f : pkg_.features) ids.insert(f.id);
        for (auto& f : pkg_.features) {
            if (!f.parent.empty() && !ids.count(f.parent))
                d_.error("KOMPOU1022", f.where, "parent feature '" + f.parent + "' does not exist", "Use the id of another feature.");
            windowsOnly(ir::windowsOnly(f));
            if (!f.configurableDirectory.empty()) unsupported(f.where + ".configurableDirectory", "configurableDirectory", "a folder the user chooses");
            if (f.level != 1)
                d_.warning("KOMPOU1813", f.where + ".level", "feature '" + f.id + "' is not installed by default, but " + aPackage(target_) + " installs it",
                           "A Linux package has no features to choose from: it installs all of them. Leave the feature and its\n"
                           "components out of the Linux build with target(), or give it level 1 there.");
        }
    }

    void components() {
        std::set<std::string> featureIds;
        for (auto& f : pkg_.features) featureIds.insert(f.id);
        if (!pkg_.components.empty() && pkg_.features.empty())
            d_.error("KOMPOU1030", "definition.features", "there are components but no features",
                     "Add features: { Main: { title: \"...\" } } and give each component feature: \"Main\".");
        for (auto& c : pkg_.components) {
            ++out_.components;
            folder(c.directory, c.where + ".directory", "KOMPOU1033", "directory");
            if (c.features.empty() && !pkg_.features.empty())
                d_.error("KOMPOU1034", c.where, "component '" + c.id + "' is not part of any feature", "Add feature: \"<feature id>\".");
            for (auto& f : c.features)
                if (!featureIds.count(f))
                    d_.error("KOMPOU1035", c.where, "feature '" + f + "' of component '" + c.id + "' does not exist", "Use the id of a feature under `features`.");
            for (auto& file : c.files) {
                ++out_.files;
                std::error_code ec;
                auto source = fs::u8path(file.source);
                if (!fs::is_symlink(source, ec) && !fs::is_regular_file(source, ec))
                    d_.error("KOMPOU1043", file.where, "source file not found: " + file.source, "Check the path; it is relative to installer.ts.");
                if (!file.name.empty() && (file.name == "." || !isFolderName(file.name)))
                    d_.error("KOMPOU1015", file.where + ".name", "'" + file.name + "' is not a valid file name", "Use a non-empty name without /.");
            }
            windowsOnly(ir::windowsOnly(c));
            if (!c.duplicateFiles.empty()) unsupported(c.where + ".duplicateFiles", "duplicateFiles", "second copies of files");
            for (auto& cf : c.createFolders) folder(cf.directory, cf.where, "KOMPOU1071", "the directory of a createFolders entry");
        }
    }
};

} // namespace

bool isInstallPath(const std::string& p) {
    if (p.size() < 2 || p[0] != '/' || hasControlCharacter(p)) return false;
    for (size_t start = 1; start <= p.size();) {
        auto slash = std::min(p.find('/', start), p.size());
        auto part = p.substr(start, slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        start = slash + 1;
    }
    return p.back() != '/';
}

bool isPackageName(const std::string& n) {
    return n.size() >= 2 && (isLower(n[0]) || isDigit(n[0])) &&
           std::all_of(n.begin(), n.end(), [](char c) { return isLower(c) || isDigit(c) || c == '+' || c == '-' || c == '.'; });
}

bool isMaintainer(const std::string& s) {
    auto open = s.find('<');
    return !hasControlCharacter(s) && open != std::string::npos && open >= 2 && s[open - 1] == ' ' && s.back() == '>' &&
           s.size() > open + 2 && s.find('<', open + 1) == std::string::npos && s.find('>') == s.size() - 1;
}

bool isVersion(const std::string& v) {
    return !v.empty() && isDigit(v[0]) &&
           std::all_of(v.begin(), v.end(), [](char c) { return isLower(c) || isUpper(c) || isDigit(c) || c == '.' || c == '+' || c == '~'; });
}

bool isRevision(const std::string& r, const std::string& target) {
    return !r.empty() && std::all_of(r.begin(), r.end(), [&](char c) { return isVersion(std::string("0") + c) || (target == "rpm" && (c == '_' || c == '^')); });
}

std::optional<uint32_t> parseMode(const std::string& mode) {
    if (mode.size() < 3 || mode.size() > 4) return std::nullopt;
    uint32_t out = 0;
    for (char c : mode) {
        if (c < '0' || c > '7') return std::nullopt;
        out = out * 8 + uint32_t(c - '0');
    }
    return out;
}

bool isDebRelation(const std::string& relation) {
    for (size_t start = 0; start <= relation.size();) {
        auto bar = std::min(relation.find('|', start), relation.size());
        std::string one = trimmed(relation.substr(start, bar - start));
        start = bar + 1;
        if (auto open = one.find('('); open != std::string::npos) {
            if (one.back() != ')') return false;
            std::string version = trimmed(one.substr(open + 1, one.size() - open - 2));
            one = trimmed(one.substr(0, open));
            size_t length = 0;
            for (const char* op : {"<<", "<=", ">=", ">>", "="})
                if (!length && version.rfind(op, 0) == 0) length = std::string(op).size();
            version = trimmed(version.substr(length));
            // A version of Debian can have an epoch and a revision: "1:2.3-4".
            if (!length || version.empty() || !isDigit(version[0]) ||
                !std::all_of(version.begin(), version.end(), [](char c) { return isVersion(std::string("0") + c) || c == ':' || c == '-'; }))
                return false;
        }
        if (auto colon = one.find(':'); colon != std::string::npos) {
            const auto architecture = one.substr(colon + 1);
            if (architecture.empty() || !std::all_of(architecture.begin(), architecture.end(), [](char c) { return isLower(c) || isDigit(c) || c == '-'; }))
                return false;
            one.resize(colon);
        }
        if (!isPackageName(one)) return false;
    }
    return true;
}

std::optional<RpmRelation> parseRpmRelation(const std::string& relation) {
    if (relation.empty() || hasControlCharacter(relation) || trimmed(relation) != relation) return std::nullopt;
    if (relation[0] == '(') {
        int open = 0;
        for (size_t i = 0; i < relation.size(); ++i) {
            open += relation[i] == '(' ? 1 : relation[i] == ')' ? -1 : 0;
            if (open == 0 && i + 1 < relation.size()) return std::nullopt;  // more than one expression
        }
        return open == 0 && relation.find(' ') != std::string::npos ? std::optional<RpmRelation>({relation, "", ""}) : std::nullopt;
    }
    std::vector<std::string> words;
    for (size_t at = 0; at < relation.size();) {
        auto end = std::min(relation.find(' ', at), relation.size());
        if (end > at) words.push_back(relation.substr(at, end - at));
        at = end + 1;
    }
    RpmRelation r{words[0], "", ""};
    const char first = r.name[0];
    if (!(isLower(first) || isUpper(first) || isDigit(first) || first == '/' || first == '_') || r.name.find_first_of(",<>=|\"'") != std::string::npos) return std::nullopt;
    if (words.size() == 1) return r;
    if (words.size() != 3) return std::nullopt;
    r.compare = words[1], r.version = words[2];
    // A version of rpm can have an epoch and a release: "1:2.3-4".
    const bool version = isDigit(r.version[0]) && std::all_of(r.version.begin(), r.version.end(), [](char c) {
        return isLower(c) || isUpper(c) || isDigit(c) || c == '.' || c == '+' || c == '~' || c == '^' || c == '_' || c == ':' || c == '-';
    });
    const bool compare = r.compare == "<" || r.compare == "<=" || r.compare == "=" || r.compare == ">=" || r.compare == ">";
    return version && compare ? std::optional<RpmRelation>(r) : std::nullopt;
}

bool check(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d) {
    size_t before = d.count(Severity::Error);
    Checker(pkg, target, out, d).run();
    return d.count(Severity::Error) == before;
}

} // namespace kompou::linuxpkg
