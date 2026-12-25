#include "pkg/Check.h"

#include "core/Text.h"
#include "msi/Lower.h"
#include "pkg/Folders.h"

#include <algorithm>
#include <cctype>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <set>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

bool isDigits(const std::string& s) {
    if (s.empty()) return false;
    for (char c : s)
        if (c < '0' || c > '9') return false;
    return true;
}

/// 1 to `most` numbers separated by ".".
bool isDottedNumbers(const std::string& v, size_t most) {
    size_t parts = 0, start = 0;
    for (;;) {
        auto dot = v.find('.', start);
        if (!isDigits(v.substr(start, dot == std::string::npos ? std::string::npos : dot - start))) return false;
        ++parts;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return parts <= most;
}

/// An absolute macOS path without empty, "." or ".." parts ("/" alone is not a folder to install into).
bool isInstallPath(const std::string& p) {
    if (p.size() < 2 || p[0] != '/' || p.back() == '/' || p.find('\0') != std::string::npos) return false;
    size_t start = 1;
    for (;;) {
        auto slash = p.find('/', start);
        auto part = p.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
        if (part.empty() || part == "." || part == "..") return false;
        if (slash == std::string::npos) return true;
        start = slash + 1;
    }
}

/// A folder name macOS accepts: not empty, no "/" and no NUL, not "..", at most 255 bytes.
/// "." is allowed: the directory is its parent.
bool isFolderName(const std::string& n) {
    return !n.empty() && n != ".." && n.size() <= 255 && n.find('/') == std::string::npos && n.find('\0') == std::string::npos;
}

std::string lowercase(std::string s) {
    for (auto& c : s) c = char(std::tolower(static_cast<unsigned char>(c)));
    return s;
}

/// Letters, digits, "_", "-" and ".": what the ids of features are made of.
bool isFeatureId(const std::string& id) {
    for (char c : id)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '-' || c == '.')) return false;
    return !id.empty();
}

/// True when the file has a CR LF line ending (a missing file is reported elsewhere).
bool hasCrLf(const std::string& path) {
    if (path.empty()) return false;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    return text.find("\r\n") != std::string::npos;
}

void needFile(const std::string& path, const std::string& where, Diagnostics& d) {
    std::error_code ec;
    if (!path.empty() && !fs::is_regular_file(fs::u8path(path), ec))
        d.error("KOMPOU1709", where, "file not found: " + path, "Check the path; it is relative to installer.ts.");
}

class Checker {
public:
    Checker(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d)
        : pkg_(pkg), target_(target), out_(out), d_(d) {}

    void run() {
        macosSection();
        directories();
        features();
        components();
        packageWide();
    }

private:
    const ir::Package& pkg_;
    std::string target_;
    Layout& out_;
    Diagnostics& d_;
    std::map<std::string, const ir::Directory*> dirs_;
    std::map<std::string, std::string> folderPaths_;  // macOS folder id -> path (installLocations applied)
    std::map<std::string, std::string> rootOf_;       // directory id -> the macOS folder it is below

    bool perMachine() const { return pkg_.product.scope == ir::InstallScope::PerMachine; }

    std::string hint(const std::string& key) const {
        return "A ." + target_ + " cannot install it. Choose per target what to install, e.g.\n" + key +
               ": target() === \"msi\" ? ... : undefined (docs/macos.md).";
    }

    /// KOMPOU1705: a declaration that only Windows Installer knows.
    void windowsOnly(const std::string& where, const std::string& key, const std::string& what) {
        d_.error("KOMPOU1705", where, "`" + key + "` (" + what + ") is Windows-only", hint(key));
    }

    /// KOMPOU1706: a declaration that the macOS targets do not support yet.
    void notYet(const std::string& where, const std::string& key, const std::string& what) {
        d_.error("KOMPOU1706", where, "`" + key + "` (" + what + ") is not supported for a ." + target_ + " yet",
                 "Leave it out of the macOS build for now: " + key + ": target() === \"msi\" ? ... : undefined (docs/macos.md).");
    }

    void needFile(const std::string& path, const std::string& where) { pkg::needFile(path, where, d_); }

    void macosSection() {
        auto& p = pkg_.macos.pkg;
        if (p.identifier.empty())
            d_.error("KOMPOU1700", p.where + ".identifier", "a ." + target_ + " needs macos.pkg.identifier",
                     "Add macos: { pkg: { identifier: \"com.example.product\" } }: the reverse-DNS name of your\n"
                     "packages. Never change it afterwards; macOS keeps the receipts of installed packages under it.");
        else if (!isReverseDnsIdentifier(p.identifier))
            d_.error("KOMPOU1701", p.where + ".identifier", "'" + p.identifier + "' is not a reverse-DNS identifier",
                     "Use two or more parts of letters, digits and \"-\", separated by \".\", e.g. \"com.example.synth\".");
        if (!p.minimumSystemVersion.empty() && !isDottedNumbers(p.minimumSystemVersion, 3))
            d_.error("KOMPOU1707", p.where + ".minimumSystemVersion",
                     "'" + p.minimumSystemVersion + "' is not a macOS version", "Use major[.minor[.patch]], e.g. \"13.0\".");
        auto& version = p.version.empty() ? pkg_.product.version : p.version;
        if (!isDottedNumbers(version, 4))
            d_.error("KOMPOU1716", p.version.empty() ? "product.version" : p.where + ".version",
                     "'" + version + "' is not a version that macOS can compare",
                     "Use one to four numbers separated by \".\", e.g. \"1.2.3\". An upgrade compares them to refuse an older package.");

        for (auto& f : macFolders()) folderPaths_[f.id] = f.path;
        for (auto& [id, path] : p.installLocations) {
            auto where = p.where + ".installLocations." + id;
            if (!findMacFolder(id)) {
                d_.error("KOMPOU1702", where, "'" + id + "' is not a macOS folder",
                         "Use one of the MacFolder ids (MacApplicationsFolder, MacVST3Folder, ...; docs/macos.md#folders).");
                continue;
            }
            if (!isInstallPath(path)) {
                d_.error("KOMPOU1703", where, "'" + path + "' is not an absolute macOS path",
                         "Write the folder as /Library/... : it starts with \"/\" and has no empty, \".\" or \"..\" parts.");
                continue;
            }
            folderPaths_[id] = path;
        }

        checkPages(pkg_, nullptr, d_);
        const std::pair<const char*, const std::string*> scripts[] = {
            {"preinstall", &p.preinstall}, {"postinstall", &p.postinstall}, {"uninstaller.script", &p.uninstaller.script}};
        for (auto& [key, path] : scripts) needFile(*path, p.where + "." + key);
        for (auto& [key, path] : scripts)
            if (hasCrLf(*path))
                d_.error("KOMPOU1712", p.where + "." + key, *path + " has Windows line endings (CRLF), which the shell of macOS cannot run",
                         "Save the script with LF line endings. In a Git checkout on Windows, keep them with a line\n"
                         "such as `macos/scripts/* text eol=lf` in .gitattributes.");
        previousFeatures();
        uninstaller();
        if (target_ == "dmg") needFile(pkg_.macos.dmg.background, pkg_.macos.dmg.where + ".background");
    }

    void previousFeatures() {
        std::set<std::string> current, ids, withFiles, seen;
        for (auto& f : pkg_.features) {
            ids.insert(f.id);
            current.insert(lowercase(f.id));
        }
        for (auto& c : pkg_.components) withFiles.insert(c.features.begin(), c.features.end());
        for (auto& previous : pkg_.macos.pkg.previousFeatures) {
            auto& id = previous.id;
            if (!isFeatureId(id))
                d_.error("KOMPOU1714", previous.where, "'" + id + "' is not the id of a feature",
                         "Give the id that the feature had in `features` of the earlier release, e.g. \"Presets\".");
            else if (current.count(lowercase(id)))
                d_.error("KOMPOU1714", previous.where, "'" + id + "' is a feature of this definition",
                         "List only features that earlier releases had and this one does not. Ids that differ only in case are the\n"
                         "same package.");
            else if (!seen.insert(lowercase(id)).second)
                d_.error("KOMPOU1714", previous.where, "'" + id + "' is listed twice", "Ids that differ only in case are the same package: list one.");
            for (size_t i = 0; i < previous.features.size(); ++i) {
                auto& now = previous.features[i];
                auto where = previous.where + "[" + std::to_string(i) + "]";
                if (!ids.count(now))
                    d_.error("KOMPOU1714", where, "feature '" + now + "' does not exist",
                             "List features of this definition that '" + id + "' became, or give [] when it was removed.");
                else if (!withFiles.count(now))
                    d_.error("KOMPOU1714", where, "feature '" + now + "' has no components, so macOS does not know whether it is installed",
                             "List the features below it that have the files of '" + id + "'.");
            }
        }
    }

    void uninstaller() {
        auto& u = pkg_.macos.pkg.uninstaller;
        if (!pkg_.macos.pkg.postinstall.empty() && u.script.empty() && u.enabled)
            d_.warning("KOMPOU1713", pkg_.macos.pkg.where + ".postinstall", "the uninstaller does not undo what postinstall does",
                       "Give macos.pkg.uninstaller: { script: \"...\" }, a script that undoes it (one that only exits with 0 when\n"
                       "there is nothing to undo), or uninstaller: false for no uninstaller (docs/macos.md#uninstalling).");
    }

    /// The macOS folder `id` (an override or the standard path), or "" when it is none.
    std::string folderPath(const std::string& id) const {
        auto it = folderPaths_.find(id);
        return it == folderPaths_.end() ? std::string() : it->second;
    }

    /// Reports a folder of Windows used where a macOS folder is needed (KOMPOU1704).
    void windowsFolder(const std::string& where, const std::string& id) {
        d_.error("KOMPOU1704", where, "'" + id + "' is a folder of Windows, which a ." + target_ + " cannot install into",
                 "Use a macOS folder (MacApplicationsFolder, MacVST3Folder, ...; docs/macos.md#folders), chosen per\n"
                 "target: parent: target() === \"msi\" ? \"ProgramFiles64Folder\" : \"MacApplicationsFolder\".");
    }

    /// KOMPOU1708: a folder of the system domain in a package that can be installed for one user.
    void systemOnly(const std::string& where, const std::string& folder) {
        d_.error("KOMPOU1708", where, folder + " exists for the whole computer only, and this package can be installed for one user",
                 "Set product.scope to \"perMachine\" (the default), or install into another folder.");
    }

    void directories() {
        for (auto& dir : pkg_.directories) dirs_.emplace(dir.id, &dir);
        std::set<std::string> broken;
        for (auto& dir : pkg_.directories) {
            if (findMacFolder(dir.id)) {
                d_.error("KOMPOU1011", dir.where, "'" + dir.id + "' is a macOS folder and cannot be redefined",
                         "Give your directory another id, or set the folder's path with macos.pkg.installLocations.");
                broken.insert(dir.id);
                continue;
            }
            if (msi::isStandardDirectory(dir.parent)) {
                windowsFolder(dir.where + ".parent", dir.parent);
                broken.insert(dir.id);
            } else if (!dirs_.count(dir.parent) && !findMacFolder(dir.parent)) {
                d_.error("KOMPOU1013", dir.where, "parent '" + dir.parent + "' of directory '" + dir.id + "' does not exist",
                         "Use another directory id or a macOS folder such as MacApplicationsFolder or MacVST3Folder.");
                broken.insert(dir.id);
            }
            if (!isFolderName(dir.name)) {
                d_.error("KOMPOU1015", dir.where, "directory name '" + dir.name + "' is not a valid folder name",
                         "Use a non-empty name without / (\".\" means the parent folder itself).");
                broken.insert(dir.id);
            }
        }
        // Paths, from the macOS folders down; a cycle is reported once per directory on it.
        std::function<std::string(const std::string&, std::set<std::string>&)> pathOf =
            [&](const std::string& id, std::set<std::string>& seen) -> std::string {
            if (auto p = out_.paths.find(id); p != out_.paths.end()) return p->second;
            if (findMacFolder(id)) {
                rootOf_[id] = id;
                return out_.paths[id] = folderPath(id);
            }
            auto it = dirs_.find(id);
            if (it == dirs_.end() || broken.count(id)) return {};
            if (!seen.insert(id).second) {
                d_.error("KOMPOU1014", it->second->where, "directory '" + id + "' is its own ancestor", "Break the cycle in the `parent` chain.");
                broken.insert(id);
                return {};
            }
            auto parent = pathOf(it->second->parent, seen);
            if (parent.empty()) {
                broken.insert(id);
                return {};
            }
            rootOf_[id] = rootOf_[it->second->parent];
            return out_.paths[id] = it->second->name == "." ? parent : parent + "/" + it->second->name;
        };
        for (auto& dir : pkg_.directories) {
            std::set<std::string> seen;
            if (pathOf(dir.id, seen).empty()) continue;
            auto root = findMacFolder(rootOf_[dir.id]);
            if (root && root->systemOnly && !perMachine() && dirs_.count(dir.parent) == 0) systemOnly(dir.where + ".parent", root->id);
        }
    }

    /// Where a component or an entry of it goes: a directory of yours or a macOS folder.
    bool usable(const std::string& id, const std::string& where, const char* missingCode, const std::string& what) {
        if (msi::isStandardDirectory(id)) {
            windowsFolder(where, id);
            return false;
        }
        if (auto folder = findMacFolder(id)) {
            if (folder->systemOnly && !perMachine()) systemOnly(where, id);
            out_.paths.emplace(id, folderPath(id));
            return true;
        }
        if (!dirs_.count(id)) {
            d_.error(missingCode, where, what + " '" + id + "' does not exist",
                     "Use one of your directories or a macOS folder such as MacApplicationsFolder (docs/macos.md#folders).");
            return false;
        }
        return out_.paths.count(id) > 0;  // a broken directory is reported already
    }

    void features() {
        std::set<std::string> ids;
        for (auto& f : pkg_.features) ids.insert(f.id);
        for (auto& f : pkg_.features)
            if (!isMsiIdentifier(f.id))
                d_.error("KOMPOU1020", f.where, "feature id '" + f.id + "' is invalid",
                         "Feature ids are letters, digits, '_' and '.', and start with a letter or '_'. macOS cannot install a\n"
                         "package with other characters in the id of a choice.");
        // Package identifiers: "<identifier>.<feature id in lowercase>", and the scripts' packages.
        std::map<std::string, std::string> packageOf;  // lowercase suffix -> what has it
        if (!pkg_.macos.pkg.preinstall.empty()) packageOf["preinstall"] = "macos.pkg.preinstall";
        if (!pkg_.macos.pkg.postinstall.empty()) packageOf["postinstall"] = "macos.pkg.postinstall";
        if (pkg_.macos.pkg.uninstaller.enabled) packageOf["uninstaller"] = "the uninstaller";
        for (auto& f : pkg_.features) {
            std::string suffix = lowercase(f.id);
            auto [it, fresh] = packageOf.emplace(suffix, "feature '" + f.id + "'");
            if (!fresh)
                d_.error("KOMPOU1710", f.where, "feature '" + f.id + "' and " + it->second + " would both be the package <identifier>." + suffix,
                         "A feature's package is named after its id in lowercase: rename the feature.");
        }
        // The installer makes JavaScript functions of a choice's attributes and names them after its id, with "_" for ".":
        // of two choices with the same name, one gets the attributes of the other.
        std::map<std::string, std::string> functionOf;
        for (auto& f : pkg_.features) {
            std::string name = lowercase(f.id);
            std::replace(name.begin(), name.end(), '.', '_');
            auto [it, fresh] = functionOf.emplace(name, f.id);
            if (!fresh && lowercase(it->second) != lowercase(f.id))
                d_.error("KOMPOU1710", f.where, "macOS cannot tell the choices of the features '" + it->second + "' and '" + f.id + "' apart",
                         "The ids differ only in '.' and '_': rename one of the features.");
        }
        for (auto& f : pkg_.features) {
            if (!f.parent.empty() && !ids.count(f.parent))
                d_.error("KOMPOU1022", f.where, "parent feature '" + f.parent + "' does not exist", "Use the id of another feature.");
            if (!f.conditions.empty()) windowsOnly(f.where + ".conditions", "conditions", "Windows Installer conditions");
            if (!f.configurableDirectory.empty())
                notYet(f.where + ".configurableDirectory", "configurableDirectory", "a folder the user chooses");
        }
    }

    void components() {
        std::set<std::string> featureIds;
        for (auto& f : pkg_.features) featureIds.insert(f.id);
        if (!pkg_.components.empty() && pkg_.features.empty())
            d_.error("KOMPOU1030", "definition.features", "there are components but no features",
                     "Add features: { Main: { title: \"...\" } } and give each component feature: \"Main\". Each feature\n"
                     "becomes a package and a choice of the macOS installer.");
        for (auto& c : pkg_.components) {
            ++out_.components;
            usable(c.directory, c.where + ".directory", "KOMPOU1033", "directory");
            if (c.features.empty() && !pkg_.features.empty())
                d_.error("KOMPOU1034", c.where, "component '" + c.id + "' is not part of any feature", "Add feature: \"<feature id>\".");
            for (auto& f : c.features)
                if (!featureIds.count(f))
                    d_.error("KOMPOU1035", c.where, "feature '" + f + "' of component '" + c.id + "' does not exist",
                             "Use the id of a feature under `features`.");
            for (auto& file : c.files) {
                ++out_.files;
                std::error_code ec;
                auto source = fs::u8path(file.source);
                if (fs::is_symlink(source, ec)) {
                    // Packaged as a link: pkg::lower looks for what it points to.
                } else if (!fs::is_regular_file(source, ec)) {
                    d_.error("KOMPOU1043", file.where, "source file not found: " + file.source, "Check the path; it is relative to installer.ts.");
                } else if (auto dir = out_.paths.find(c.directory);
                           dir != out_.paths.end() && endsWith(dir->second, ".framework/Versions") &&
                           (file.name.empty() ? source.filename().u8string() : file.name) == "Current") {
                    d_.error("KOMPOU1711", file.where, file.source + " is a file, not the symbolic link that a framework has there",
                             "Git writes a link as a text file when core.symlinks is off, the default on Windows without the developer\n"
                             "mode. Turn both on and check the files out again, or build the package on macOS or Linux.");
                }
                if (!file.permissions.empty()) windowsOnly(file.where + ".permissions", "permissions", "Windows permissions, SDDL");
                if (file.font) windowsOnly(file.where + ".font", "font", "registering a font with Windows");
            }
            if (!c.condition.empty()) windowsOnly(c.where + ".condition", "condition", "a Windows Installer condition");
            const std::tuple<bool, const char*, const char*> lists[] = {
                {!c.registry.empty(), "registry", "registry values"},
                {!c.removeRegistry.empty(), "removeRegistry", "removing registry values"},
                {!c.shortcuts.empty(), "shortcuts", "Start menu and desktop shortcuts"},
                {!c.removeFiles.empty(), "removeFiles", "files Windows Installer removes"},
                {!c.environment.empty(), "environment", "environment variables of Windows"},
                {!c.services.empty(), "services", "Windows services"},
                {!c.iniFiles.empty(), "iniFiles", ".ini file entries"},
                {!c.extensions.empty(), "extensions", "file types registered with Windows"},
                {!c.classes.empty(), "classes", "COM classes"},
                {!c.typeLibs.empty(), "typeLibs", "COM type libraries"},
                {!c.moveFiles.empty(), "moveFiles", "files Windows Installer copies or moves"},
            };
            for (auto& [present, key, what] : lists)
                if (present) windowsOnly(c.where + "." + key, key, what);
            if (!c.duplicateFiles.empty()) notYet(c.where + ".duplicateFiles", "duplicateFiles", "second copies of files");
            for (auto& cf : c.createFolders) {
                usable(cf.directory, cf.where, "KOMPOU1071", "the directory of a createFolders entry");
                if (!cf.permissions.empty()) windowsOnly(cf.where + ".permissions", "permissions", "Windows permissions, SDDL");
            }
        }
    }

    void packageWide() {
        for (auto& e : pkg_.native) {
            if (e.kind == "firewall") windowsOnly(e.where, "firewall", "a rule of the Windows firewall");
            else if (e.kind == "configEdit") windowsOnly(e.where, "configEdits", "configuration edits run by Windows Installer");
            else if (e.kind == "scheduledTask") windowsOnly(e.where, "scheduledTasks", "tasks of the Windows Task Scheduler");
            else windowsOnly(e.where, "closeApplications", "programs Windows Installer closes");
        }
        if (!pkg_.customActions.empty())
            windowsOnly(pkg_.customActions.front().where, "customActions", "custom actions run by Windows Installer");
        if (!pkg_.searches.empty()) windowsOnly(pkg_.searches.front().where, "searches", "registry and file searches of Windows Installer");
        if (!pkg_.launchConditions.empty())
            windowsOnly(pkg_.launchConditions.front().where, "launchConditions", "Windows Installer conditions");
        if (!pkg_.msi.tables.empty()) windowsOnly(pkg_.msi.tables.front().where, "tables", "rows of Windows Installer tables");
        if (!pkg_.msi.sequenceEntries.empty())
            windowsOnly(pkg_.msi.sequenceEntries.front().where, "sequences", "Windows Installer sequences");
        if (!pkg_.msi.binaries.empty()) windowsOnly("definition.binaries", "binaries", "the Binary table of Windows Installer");
        if (!pkg_.ui.pages.empty()) windowsOnly(pkg_.ui.pages.front().where, "ui.pages", "pages of the Windows Installer dialogs");
    }
};

} // namespace

void checkPages(const ir::Package& pkg, const ir::Package* checked, Diagnostics& d) {
    auto& p = pkg.macos.pkg;
    auto page = [&](const std::string& key, std::string ir::MacPkg::*field) {
        const auto& path = p.*field;
        if (path.empty() || (checked && checked->macos.pkg.*field == path)) return;
        const auto where = p.where + "." + key;
        const auto extension = lowercase(fs::u8path(path).extension().u8string());
        std::error_code ec;
        if (extension == ".rtfd") {
            if (!fs::is_regular_file(fs::u8path(path) / "TXT.rtf", ec))
                d.error("KOMPOU1709", where, "file not found: " + path + "/TXT.rtf",
                        "An .rtfd page is a folder with the text, TXT.rtf, and its pictures, as TextEdit saves it. Check the path; it\n"
                        "is relative to installer.ts.");
            return;
        }
        needFile(path, where, d);
        if (extension != ".html" && extension != ".htm") return;
        std::ifstream in(fs::u8path(path), std::ios::binary);
        std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
        if (lowercase(text).find("<img") != std::string::npos)
            d.warning("KOMPOU1720", where, path + " has a picture (<img>), which Installer does not show in an .html page",
                      "Make the page an .rtfd, a folder with the text and its pictures, as TextEdit saves it (docs/macos.md#pages-and-pictures).");
    };
    page("welcome", &ir::MacPkg::welcome);
    page("readme", &ir::MacPkg::readme);
    page("license", &ir::MacPkg::license);
    page("conclusion", &ir::MacPkg::conclusion);
    if (!checked || checked->macos.pkg.background != p.background) needFile(p.background, p.where + ".background", d);
    if (!checked || checked->macos.pkg.backgroundDark != p.backgroundDark) needFile(p.backgroundDark, p.where + ".background.dark", d);
}

bool isReverseDnsIdentifier(const std::string& id) {
    size_t parts = 0, start = 0;
    for (;;) {
        auto dot = id.find('.', start);
        auto part = id.substr(start, dot == std::string::npos ? std::string::npos : dot - start);
        if (part.empty()) return false;
        for (char c : part)
            if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '-')) return false;
        ++parts;
        if (dot == std::string::npos) break;
        start = dot + 1;
    }
    return parts >= 2;
}

bool check(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d) {
    size_t before = d.count(Severity::Error);
    Checker(pkg, target, out, d).run();
    return d.count(Severity::Error) == before;
}

} // namespace kompou::pkg
