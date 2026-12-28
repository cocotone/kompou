#include "msi/Lower.h"

#include "core/Text.h"
#include "core/Uuid.h"
#include "msi/Sequences.h"
#include "msi/Ui.h"
#include "msi/ShortNames.h"
#include "linuxpkg/Folders.h"
#include "pkg/Folders.h"

#include <choc/text/choc_JSON.h>

#include <windows.h>
#include <msi.h>
#include <sddl.h>

#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <set>

#pragma comment(lib, "version.lib")
#pragma comment(lib, "advapi32.lib")

namespace fs = std::filesystem;

namespace kompou::msi {

namespace {

// ---------------------------------------------------------------------------
// Permissions of registry keys.

/// Whether the access list of the self-relative security descriptor `sd` (of
/// ConvertStringSecurityDescriptorToSecurityDescriptorW) lets anyone but administrators, SYSTEM and the accounts of
/// services change a registry key. Entries that deny are not looked at.
bool usersMayWriteKey(const void* sd) {
    auto* p = static_cast<const unsigned char*>(sd);
    auto u16 = [](const unsigned char* q) { return unsigned(q[0]) | unsigned(q[1]) << 8; };
    auto u32 = [&](const unsigned char* q) { return u16(q) | u16(q + 2) << 16; };
    if (!(u16(p + 2) & 0x0004)) return false;  // SE_DACL_PRESENT
    const unsigned dacl = u32(p + 16);
    if (!dacl) return true;  // a NULL access list: everyone may do everything
    // KEY_SET_VALUE, KEY_CREATE_SUB_KEY, KEY_CREATE_LINK, DELETE, WRITE_DAC, WRITE_OWNER, GENERIC_ALL, GENERIC_WRITE
    const unsigned write = 0x2 | 0x4 | 0x20 | 0x10000 | 0x40000 | 0x80000 | 0x10000000 | 0x40000000;
    const unsigned char* acl = p + dacl;
    const unsigned char* end = acl + u16(acl + 2);
    const unsigned char* ace = acl + 8;
    for (unsigned i = u16(acl + 4); i && ace + 16 <= end; --i, ace += u16(ace + 2)) {
        if (u16(ace + 2) < 16) break;
        if (ace[0] != 0 && ace[0] != 9) continue;  // ACCESS_ALLOWED_ACE_TYPE, ACCESS_ALLOWED_CALLBACK_ACE_TYPE
        if (!(u32(ace + 4) & write)) continue;
        const unsigned char* sid = ace + 8;
        const unsigned count = sid[1], authority = sid[7];  // the other five bytes of the authority are 0
        if (sid + 8 + 4 * count > end || !count) return true;
        const unsigned first = u32(sid + 8), last = u32(sid + 8 + 4 * (count - 1));
        // CREATOR OWNER, OWNER RIGHTS
        if (authority == 3 && (first == 0 || first == 4)) continue;
        // SYSTEM, LOCAL SERVICE, NETWORK SERVICE; Administrators; the SIDs of services; the administrators of a domain
        // or of the PC (Administrator, Domain, Schema and Enterprise Admins)
        if (authority == 5 && ((count == 1 && first >= 18 && first <= 20) || (count == 2 && first == 32 && last == 544) || first == 80 ||
                               (first == 21 && (last == 500 || last == 512 || last == 518 || last == 519))))
            continue;
        return true;
    }
    return false;
}

/// Whether every Windows has the key `key` (lower case) of HKEY_LOCAL_MACHINE. Below System only the keys down to
/// Services: the key of a service is the product's own. Without the keys of companies and of policies: see
/// keyOfCompanyInWindows and keyOfPolicies.
bool keyOfWindows(const std::string& key) {
    static const std::set<std::string> keys = {
        "software", "software\\classes", "software\\classes\\*", "software\\classes\\appid", "software\\classes\\clsid",
        "software\\classes\\directory", "software\\classes\\folder", "software\\classes\\interface", "software\\classes\\typelib",
        "software\\clients", "software\\registeredapplications", "software\\wow6432node", "system",
        "system\\currentcontrolset", "system\\currentcontrolset\\control", "system\\currentcontrolset\\enum",
        "system\\currentcontrolset\\services", "system\\currentcontrolset\\services\\eventlog",
        "system\\currentcontrolset\\services\\eventlog\\application", "system\\currentcontrolset\\services\\eventlog\\system"};
    auto below = [&](const char* folder) { return key == folder || startsWith(key, std::string(folder) + "\\"); };
    return keys.count(key) || below("system\\currentcontrolset\\control");
}

/// The part of `key` (lower case) below Software or Software\WOW6432Node; "" for other keys.
std::string belowSoftware(const std::string& key) {
    for (std::string prefix : {"software\\wow6432node\\", "software\\"})
        if (startsWith(key, prefix)) return key.substr(prefix.size());
    return {};
}

/// Whether `key` (lower case) of HKEY_LOCAL_MACHINE or HKEY_CURRENT_USER is, or is below, one of the two keys where
/// administrators set policies (KOMPOU1174). Windows lets users only read them, in HKEY_CURRENT_USER too, although the rest
/// of Software there is the user's own.
bool keyOfPolicies(const std::string& key) {
    const auto rest = belowSoftware(key) + "\\";
    return startsWith(rest, "policies\\") || startsWith(rest, "microsoft\\windows\\currentversion\\policies\\");
}

/// Whether `key` (lower case) of HKEY_LOCAL_MACHINE is, or is below, the key of a company that a new Windows already has
/// below Software or Software\WOW6432Node: such a key is hardly the package's own (KOMPOU1173).
///
/// The list comes from the snapshots that extras/sandbox-e2e takes before it installs anything (Windows 11 Pro, build 26300,
/// x64); to check it on another Windows, look for "key:HKLM\SOFTWARE\<name>" in a file snapshots/*-before.txt. Intel is there
/// for a video decoder of Windows, Google (64-bit only) for the sign-in of Microsoft in Chrome. One list serves both sides.
/// The other keys there are no companies, and are not looked at here:
/// - parts of Windows: Classes, Clients, DefaultUserEnvironment, ODBC, Policies, RegisteredApplications, Setup, WOW6432Node;
/// - OEM and Partner: words for whoever built the PC, not the name of a company.
/// Below Policies there are companies again (Policies\Microsoft), but those keys are for administrators: see keyOfPolicies.
bool keyOfCompanyInWindows(const std::string& key) {
    static const std::set<std::string> companies = {"google", "intel", "microsoft"};
    const auto rest = belowSoftware(key);
    return companies.count(rest.substr(0, rest.find('\\'))) != 0;
}

// ---------------------------------------------------------------------------
// Standard directories (Windows Installer reference: "System Folder Properties").
struct StdDir {
    const char* id;
    const char* defaultDir;  // any valid name; Windows Installer replaces it at run time
    bool profile;            // lives in the user profile (ICE38/ICE64 rules apply)
    bool bits32;             // 32-bit location on 64-bit Windows (ICE80)
};

const StdDir kStdDirs[] = {
    {"AdminToolsFolder", "Admin", true, false},
    {"AppDataFolder", "AppData", true, false},
    {"CommonAppDataFolder", "CAppData", false, false},
    {"CommonFiles64Folder", "CFiles64", false, false},
    {"CommonFilesFolder", "CFiles", false, true},
    {"DesktopFolder", "Desktop", true, false},
    {"FavoritesFolder", "Favs", true, false},
    {"FontsFolder", "Fonts", false, false},
    {"LocalAppDataFolder", "LAppData", true, false},
    {"MyPicturesFolder", "MyPics", true, false},
    {"NetHoodFolder", "NetHood", true, false},
    {"PersonalFolder", "Personal", true, false},
    {"PrintHoodFolder", "PrnHood", true, false},
    {"ProgramFiles64Folder", "PFiles64", false, false},
    {"ProgramFilesFolder", "PFiles", false, true},
    {"ProgramMenuFolder", "PMenu", true, false},
    {"RecentFolder", "Recent", true, false},
    {"SendToFolder", "SendTo", true, false},
    {"StartMenuFolder", "SMenu", true, false},
    {"StartupFolder", "Startup", true, false},
    {"System16Folder", "Sys16", false, true},
    {"System64Folder", "Sys64", false, false},
    {"SystemFolder", "System", false, true},
    {"TempFolder", "Temp", false, false},
    {"TemplateFolder", "Template", true, false},
    {"WindowsFolder", "Windows", false, false},
    {"WindowsVolume", "WinVol", false, false},
};

const StdDir* findStdDir(const std::string& id) {
    for (auto& d : kStdDirs)
        if (id == d.id) return &d;
    return nullptr;
}

// Properties whose values come from `product` and must not be set directly.
const std::set<std::string> kIdentityProps = {"ProductCode", "ProductName", "ProductVersion", "ProductLanguage",
                                              "Manufacturer", "UpgradeCode"};

std::string limitId(const std::string& id) {
    if (id.size() <= 72) return id;
    auto h = formatGuid(uuidV5(kKompouNamespace, id));
    return id.substr(0, 60) + "_" + h.substr(1, 8);
}

struct FileVersionInfo {
    std::string version;
    std::string language;
};

std::optional<FileVersionInfo> readFileVersion(const std::string& path) {
    auto w = widen(path);
    DWORD dummy = 0;
    DWORD size = GetFileVersionInfoSizeW(w.c_str(), &dummy);
    if (!size) return std::nullopt;
    std::vector<char> buf(size);
    if (!GetFileVersionInfoW(w.c_str(), 0, size, buf.data())) return std::nullopt;
    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT len = 0;
    if (!VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &len) || !ffi) return std::nullopt;
    FileVersionInfo info;
    info.version = std::to_string(HIWORD(ffi->dwFileVersionMS)) + "." + std::to_string(LOWORD(ffi->dwFileVersionMS)) + "." +
                   std::to_string(HIWORD(ffi->dwFileVersionLS)) + "." + std::to_string(LOWORD(ffi->dwFileVersionLS));
    struct LangCp { WORD lang, cp; }* tr = nullptr;
    if (VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len) && tr &&
        len >= sizeof(LangCp))
        info.language = std::to_string(tr->lang);
    else
        info.language = "0";
    return info;
}

/// Validates "a.b.c[.d]" with ProductVersion limits (reference: "ProductVersion Property").
bool validProductVersion(const std::string& v, std::string& why) {
    auto parts = split(v, '.');
    if (parts.size() < 2 || parts.size() > 4) {
        why = "must have 2 to 4 dot-separated numbers";
        return false;
    }
    const long limits[] = {255, 255, 65535, 65535};
    for (size_t i = 0; i < parts.size(); ++i) {
        if (parts[i].empty() || parts[i].size() > 5 || parts[i].find_first_not_of("0123456789") != std::string::npos) {
            why = "part '" + parts[i] + "' is not a number";
            return false;
        }
        if (std::stol(parts[i]) > limits[i]) {
            why = "part " + std::to_string(i + 1) + " exceeds " + std::to_string(limits[i]);
            return false;
        }
    }
    return true;
}

class Lowerer {
public:
    Lowerer(const ir::Package& p, const LowerOptions& o, LowerResult& r, Diagnostics& d)
        : pkg(p), opt(o), out(r), db(r.db), diags(d) {}

    bool run() {
        try {
            productAndProperties();
            directories();
            features();
            collectFileKeys();
            components();
            registryKeyPermissions();
            removeProfileFolders();
            iconsAndBinaries();
            majorUpgrade();
            launchConditions();
            searches();
            customActions();
            nativeActions();
            dialogs();
            if (diags.hasErrors()) return false;
            sequences();
            rawTables();
            emitStandardDirs();
            media();
            finishProperties();
            summary();
        } catch (const FatalError& e) {
            diags.add(e.diag);
            return false;
        }
        if (diags.hasErrors()) return false;
        return db.validate(diags);
    }

private:
    const ir::Package& pkg;
    const LowerOptions& opt;
    LowerResult& out;
    Database& db;
    Diagnostics& diags;
    std::set<std::string> writableKeys;  // Registry ids whose `permissions` let users change the key

    std::vector<std::pair<std::string, std::string>> props;  // ordered Property table
    std::vector<std::string> secureProps;
    std::vector<std::string> hiddenProps;  // MsiHiddenProperties
    std::vector<std::string> secretProps;  // the properties of the definition whose values stay out of the log
    std::map<std::string, const ir::Directory*> userDirs;
    std::set<std::string> referencedStdDirs;
    std::map<std::string, ShortNameScope> scopes;  // per directory id

    struct FileInfo {
        std::string key;
        std::string component;
        std::string directory;
        std::string longName;
    };
    std::map<const ir::File*, FileInfo> fileInfo;
    std::map<std::string, FileInfo> filesByKey;
    std::set<std::string> featureIds;
    std::set<std::string> iconIds;
    int fileSequence = 0;
    // directories created by this package under a per-user profile folder (ICE64)
    std::set<std::string> removedFolders;
    std::map<std::string, std::vector<SequenceTable>::size_type> seqIndex;
    std::vector<SequenceTable> seqTables;
    StandardActionNeeds needs;
    std::vector<ir::SequenceEntry> generatedSequenceEntries;

    // ---------------------------------------------------------------- product
    void setProp(const std::string& name, const std::string& value) {
        for (auto& [k, v] : props)
            if (k == name) {
                v = value;
                return;
            }
        props.emplace_back(name, value);
    }

    void productAndProperties() {
        auto& p = pkg.product;
        if (p.name.empty())
            diags.error("KOMPOU1001", "product.name", "product name is empty", "Set product.name, e.g. \"Hello App\".");
        if (p.manufacturer.empty())
            diags.error("KOMPOU1001", "product.manufacturer", "manufacturer is empty",
                        "Set product.manufacturer, e.g. \"Example Corp\".");
        std::string why;
        if (!validProductVersion(p.version, why))
            diags.error("KOMPOU1002", "product.version", "invalid version '" + p.version + "': " + why,
                        "Use major.minor.build where major and minor are 0-255 and build is 0-65535, e.g. \"1.2.3\".");
        else if (split(p.version, '.').size() == 4)
            diags.warning("KOMPOU1003", "product.version",
                          "the fourth version field is ignored by Windows Installer when comparing versions",
                          "Encode the change in the first three fields, otherwise major upgrades will not detect it.");
        if (!parseGuid(p.upgradeCode))
            diags.error("KOMPOU1004", "product.upgradeCode", "upgradeCode '" + p.upgradeCode + "' is not a GUID",
                        "Generate one GUID per product line and never change it, e.g. run `kompou guid`.");

        std::string productCode;
        if (p.productCode) {
            productCode = *p.productCode;
        } else {
            // Derived from upgrade code + version + platform: a new version gets a new ProductCode,
            // which is what a major upgrade requires (reference: "Changing the Product Code").
            productCode = formatGuid(
                uuidV5(kKompouNamespace, "kompou-product|" + toUpperAscii(p.upgradeCode) + "|" + p.version + "|" +
                                            std::to_string(int(p.platform))));
        }
        setProp("ProductCode", productCode);
        setProp("ProductName", p.name);
        setProp("ProductVersion", p.version);
        setProp("ProductLanguage", std::to_string(p.language));
        setProp("Manufacturer", p.manufacturer);
        setProp("UpgradeCode", p.upgradeCode);
        // ALLUSERS / MSIINSTALLPERUSER (reference: "Single Package Authoring").
        if (p.scope == ir::InstallScope::PerMachine) {
            setProp("ALLUSERS", "1");
        } else {
            setProp("ALLUSERS", "2");
            setProp("MSIINSTALLPERUSER", "1");
            // First, unless `secureProperties` lists it (then it keeps its place there).
            auto& listed = pkg.msi.secureProperties;
            if (p.scope == ir::InstallScope::PerUserOrMachine &&
                std::find(listed.begin(), listed.end(), "MSIINSTALLPERUSER") == listed.end())
                secureProps.push_back("MSIINSTALLPERUSER");
        }
        auto& a = pkg.arp;
        if (a.noModify) setProp("ARPNOMODIFY", "1");
        if (a.noRepair) setProp("ARPNOREPAIR", "1");
        if (a.noRemove) setProp("ARPNOREMOVE", "1");
        if (!a.contact.empty()) setProp("ARPCONTACT", a.contact);
        if (!a.helpLink.empty()) setProp("ARPHELPLINK", a.helpLink);
        if (!a.helpTelephone.empty()) setProp("ARPHELPTELEPHONE", a.helpTelephone);
        if (!a.aboutLink.empty()) setProp("ARPURLINFOABOUT", a.aboutLink);
        if (!a.updateLink.empty()) setProp("ARPURLUPDATEINFO", a.updateLink);
        if (!a.comments.empty()) setProp("ARPCOMMENTS", a.comments);
        if (!a.readme.empty()) setProp("ARPREADME", a.readme);
        if (!a.icon.empty()) setProp("ARPPRODUCTICON", a.icon);

        for (auto& [k, v] : pkg.msi.properties) {
            if (kIdentityProps.count(k)) {
                diags.error("KOMPOU1005", "properties." + k, "property " + k + " is derived from `product`",
                            "Remove it from `properties` and set the matching field of `product` instead.");
                continue;
            }
            if (k == "SecureCustomProperties") {
                diags.error("KOMPOU1006", "properties.SecureCustomProperties", "SecureCustomProperties is generated",
                            "List the property names in `secureProperties: [...]` instead.");
                continue;
            }
            if (k == "MsiHiddenProperties") {
                diags.error("KOMPOU1009", "properties.MsiHiddenProperties", "MsiHiddenProperties is generated",
                            "List the property names in `hiddenProperties: [...]` instead.");
                continue;
            }
            setProp(k, v);
        }
        for (auto& s : pkg.msi.secureProperties) {
            if (toUpperAscii(s) != s)
                diags.error("KOMPOU1007", "secureProperties", "secure property '" + s + "' is not a public property",
                            "Only public properties (ALL UPPERCASE names) can be passed to the server-side install.");
            if (std::find(secureProps.begin(), secureProps.end(), s) == secureProps.end()) secureProps.push_back(s);
        }
        for (auto& h : pkg.msi.hiddenProperties)
            if (std::find(hiddenProps.begin(), hiddenProps.end(), h) == hiddenProps.end()) hiddenProps.push_back(h);
        // The actions are made before the dialogs, which add the password fields to hiddenProps: collect them here.
        secretProps = hiddenProps;
        for (auto& page : pkg.ui.pages)
            for (auto& c : page.controls)
                if (c.password && !c.property.empty()) secretProps.push_back(c.property);
    }

    void finishProperties() {
        if (!secureProps.empty()) setProp("SecureCustomProperties", join(secureProps, ";"));
        if (!hiddenProps.empty()) setProp("MsiHiddenProperties", join(hiddenProps, ";"));
        auto& t = db.table("Property");
        for (auto& [k, v] : props) {
            if (v.empty()) {
                diags.error("KOMPOU1008", "properties." + k, "property " + k + " has an empty value",
                            "Windows Installer cannot store empty property values; remove the property or give it a value.");
                continue;
            }
            t.add({{"Property", k}, {"Value", v}}, "properties." + k);
        }
    }

    // ---------------------------------------------------------------- directories
    bool isKnownDirectory(const std::string& id) { return userDirs.count(id) || findStdDir(id) || id == "TARGETDIR"; }

    /// Root standard directory of `id` and its full path (lowercase) for GUID identities.
    std::string directoryRoot(const std::string& id) {
        std::string cur = id;
        for (int guard = 0; guard < 128; ++guard) {
            auto it = userDirs.find(cur);
            if (it == userDirs.end()) return cur;
            cur = it->second->parent;
        }
        return cur;
    }

    std::string directoryPath(const std::string& id) {
        std::vector<std::string> parts;
        std::string cur = id;
        for (int guard = 0; guard < 128; ++guard) {
            auto it = userDirs.find(cur);
            if (it == userDirs.end()) {
                parts.push_back(cur);
                break;
            }
            if (it->second->name != ".") parts.push_back(it->second->name);
            cur = it->second->parent;
        }
        std::string path;
        for (auto i = parts.rbegin(); i != parts.rend(); ++i) path += (path.empty() ? "" : "\\") + *i;
        return toLowerAscii(path);
    }

    bool inProfile(const std::string& dir) {
        auto sd = findStdDir(directoryRoot(dir));
        return sd && sd->profile;
    }
    bool in32BitLocation(const std::string& dir) {
        auto sd = findStdDir(directoryRoot(dir));
        return sd && sd->bits32;
    }

    void referenceDir(const std::string& id) {
        if (findStdDir(id)) referencedStdDirs.insert(id);
    }

    /// Reports a folder of macOS used as `key` ("parent", "directory", "createFolders") where a .msi needs a folder of
    /// Windows: most likely the definition is for macOS and the target is the wrong one. False when `folder` is no macOS
    /// folder. The same for a folder of Linux.
    bool macFolder(const char* code, const std::string& where, const std::string& what, const std::string& key, const std::string& folder) {
        if (linuxpkg::findLinuxFolder(folder)) {
            std::string choice = "target() === \"deb\" || target() === \"rpm\" ? \"" + folder + "\" : \"ProgramFiles64Folder\"";
            if (key == "createFolders") choice = "[" + choice + "]";
            diags.error(code, where, what + " is a folder of Linux, which a .msi cannot install into",
                        "For a Linux package, build with --target deb or rpm. For both, choose the folder per target:\n" + key + ": " + choice + ".");
            return true;
        }
        if (!kompou::pkg::findMacFolder(folder)) return false;
        std::string choice = "target() === \"msi\" ? \"ProgramFiles64Folder\" : \"" + folder + "\"";
        if (key == "createFolders") choice = "[" + choice + "]";
        diags.error(code, where, what + " is a folder of macOS, which a .msi cannot install into",
                    "For a macOS package, build with --target pkg or dmg (in kompou-gui, choose .pkg or .dmg next to Build).\n"
                    "For both, choose the folder per target:\n" + key + ": " + choice + ".");
        return true;
    }

    void directories() {
        for (auto& d : pkg.directories) {
            if (!isMsiIdentifier(d.id)) {
                diags.error("KOMPOU1010", d.where, "directory id '" + d.id + "' is not a valid identifier",
                            "Use letters, digits, '_' and '.', starting with a letter or '_' (max 72 chars).");
                continue;
            }
            if (findStdDir(d.id) || d.id == "TARGETDIR") {
                diags.error("KOMPOU1011", d.where, "'" + d.id + "' is a standard folder and cannot be redefined",
                            "Use it as `parent` of your own directory instead, e.g. INSTALLFOLDER: { parent: \"" + d.id +
                                "\", name: \"My App\" }.");
                continue;
            }
            if (userDirs.count(d.id)) {
                diags.error("KOMPOU1012", d.where, "directory '" + d.id + "' is defined twice", "Remove one definition.");
                continue;
            }
            userDirs[d.id] = &d;
        }
        // Parent validation + cycle detection.
        for (auto& [id, d] : userDirs) {
            if (!isKnownDirectory(d->parent)) {
                if (macFolder("KOMPOU1013", d->where, "parent '" + d->parent + "' of directory '" + id + "'", "parent", d->parent))
                    continue;
                diags.error("KOMPOU1013", d->where, "parent '" + d->parent + "' of directory '" + id + "' does not exist",
                            "Use another directory id or a standard folder such as ProgramFiles64Folder, ProgramFilesFolder,\n"
                            "ProgramMenuFolder, DesktopFolder, CommonAppDataFolder, LocalAppDataFolder.");
                continue;
            }
            std::set<std::string> seen{id};
            std::string cur = d->parent;
            while (userDirs.count(cur)) {
                if (!seen.insert(cur).second) {
                    diags.error("KOMPOU1014", d->where, "directory '" + id + "' is its own ancestor",
                                "Break the cycle in the `parent` chain.");
                    break;
                }
                cur = userDirs[cur]->parent;
            }
            if (d->name.empty() || (d->name != "." && !isValidLongName(d->name)))
                diags.error("KOMPOU1015", d->where, "directory name '" + d->name + "' is not a valid folder name",
                            "Use a non-empty name without \\ / : * ? \" < > |.");
            if (pkg.product.platform == ir::Platform::X86 && directoryRoot(id).find("64") != std::string::npos)
                diags.error("KOMPOU1016", d->where, "a 32-bit (x86) package cannot use " + directoryRoot(id),
                            "Use ProgramFilesFolder/CommonFilesFolder/SystemFolder, or set product.platform to \"x64\".");
        }
        if (diags.hasErrors()) return;

        auto& t = db.table("Directory");
        t.add({{"Directory", std::string("TARGETDIR")}, {"DefaultDir", std::string("SourceDir")}});
        for (auto& d : pkg.directories) referenceDir(d.parent);
        // Standard folders that are actually used are added lazily in emitStandardDirs().
        for (auto& d : pkg.directories) {
            std::string dd;
            if (d.name == ".") dd = ".";
            else dd = scopes[d.parent].makeFilename(d.name, d.shortName);
            t.add({{"Directory", d.id}, {"Directory_Parent", d.parent}, {"DefaultDir", dd}}, d.where);
        }
    }

    void emitStandardDirs() {
        // Standard folders referenced from any directory-like column (including raw rows).
        for (auto& [name, tbl] : db.tables) {
            if (name == "Directory" || name == "Property") continue;
            for (size_t ci = 0; ci < tbl.def.columns.size(); ++ci) {
                auto& cn = tbl.def.columns[ci].name;
                if (cn.find("Dir") == std::string::npos && tbl.def.columns[ci].vKeyTable != "Directory") continue;
                for (auto& row : tbl.rows)
                    if (auto v = std::get_if<std::string>(&row[ci])) referenceDir(*v);
            }
        }
        auto& t = db.table("Directory");
        for (auto& id : referencedStdDirs) {
            auto sd = findStdDir(id);
            t.add({{"Directory", id}, {"Directory_Parent", std::string("TARGETDIR")}, {"DefaultDir", std::string(sd->defaultDir)}});
        }
    }

    // ---------------------------------------------------------------- features
    void features() {
        auto& t = db.table("Feature");
        int displayCounter = 1;
        for (auto& f : pkg.features) {
            if (!isMsiIdentifier(f.id) || f.id.size() > 38) {
                diags.error("KOMPOU1020", f.where, "feature id '" + f.id + "' is invalid",
                            "Feature ids are identifiers of at most 38 characters (Feature.Feature is s38).");
                continue;
            }
            if (!featureIds.insert(f.id).second) {
                diags.error("KOMPOU1021", f.where, "feature '" + f.id + "' is defined twice", "Remove one definition.");
                continue;
            }
        }
        for (auto& f : pkg.features) {
            if (!f.parent.empty() && !featureIds.count(f.parent))
                diags.error("KOMPOU1022", f.where, "parent feature '" + f.parent + "' does not exist",
                            "Define the parent feature or remove `parent`.");
            if (!f.configurableDirectory.empty() &&
                (!userDirs.count(f.configurableDirectory) || toUpperAscii(f.configurableDirectory) != f.configurableDirectory))
                diags.error("KOMPOU1023", f.where,
                            "configurableDirectory '" + f.configurableDirectory + "' must be one of your directories with an UPPERCASE id",
                            "Windows Installer only lets users change public (uppercase) directory properties.");
            int display = 0;
            if (f.display == "expand") display = displayCounter++ * 2 + 1;
            else if (f.display == "collapse") display = displayCounter++ * 2;
            else if (f.display != "hidden")
                diags.error("KOMPOU1024", f.where, "display must be expand | collapse | hidden", "Fix the `display` value.");
            // Feature.Attributes bits (reference: "Feature Table").
            int attrs = 0;
            if (!f.allowAdvertise) attrs |= 8;  // msidbFeatureAttributesDisallowAdvertise
            if (!f.allowAbsent) attrs |= 16;    // msidbFeatureAttributesUIDisallowAbsent
            Row& r = t.add({{"Feature", f.id}, {"Title", f.title}, {"Description", f.description}, {"Display", display},
                            {"Level", f.level}, {"Attributes", attrs}},
                           f.where);
            if (!f.parent.empty()) r[1] = f.parent;
            if (!f.configurableDirectory.empty()) r[6] = f.configurableDirectory;
            featureConditions(f);
        }
    }

    /// Condition table (reference: "Condition Table"): CostFinalize sets the feature's level to
    /// `level` when `condition` is true; level 0 disables the feature (it is neither installed nor shown).
    void featureConditions(const ir::Feature& f) {
        std::set<int> levels;
        for (auto& c : f.conditions) {
            if (c.level < 0 || c.level > 32767) {
                diags.error("KOMPOU1025", c.where + ".level", "feature condition level " + std::to_string(c.level) + " is out of range",
                            "Use 0 to disable the feature, or an install level from 1 to 32767 (1 = installed by default).");
                continue;
            }
            if (c.condition.empty()) continue;  // KOMPOU0103 already reported
            if (!levels.insert(c.level).second) {
                diags.error("KOMPOU1026", c.where, "feature '" + f.id + "' has two conditions for level " + std::to_string(c.level),
                            "The Condition table key is (feature, level): combine them into one condition with OR.");
                continue;
            }
            // A condition that disables the feature while it is being removed leaves it installed:
            // Windows Installer does not uninstall a feature whose level is 0.
            if (c.level == 0 && c.condition.find("Installed") == std::string::npos &&
                c.condition.find("REMOVE") == std::string::npos)
                diags.warning("KOMPOU1027", c.where,
                              "condition '" + c.condition + "' disables feature '" + f.id + "' during maintenance and uninstall too",
                              "A feature with level 0 is not removed on uninstall. Limit the condition to the first install,\n"
                              "e.g. condition: \"NOT Installed AND (" + c.condition + ")\".");
            db.table("Condition").add({{"Feature_", f.id}, {"Level", c.level}, {"Condition", c.condition}}, c.where);
        }
    }

    // ---------------------------------------------------------------- components
    void collectFileKeys() {
        for (auto& c : pkg.components) {
            for (size_t i = 0; i < c.files.size(); ++i) {
                auto& f = c.files[i];
                FileInfo info;
                info.component = c.id;
                info.directory = c.directory;
                info.longName = f.name.empty() ? fs::u8path(f.source).filename().u8string() : f.name;
                if (!f.id.empty()) info.key = f.id;
                else if (c.files.size() == 1) info.key = c.id;
                else info.key = limitId(c.id + "." + toMsiIdentifier(info.longName));
                if (!isMsiIdentifier(info.key)) {
                    diags.error("KOMPOU1100", f.where, "file id '" + info.key + "' is not a valid identifier",
                                "Use letters, digits, '_' and '.', starting with a letter or '_' (max 72 chars).");
                    continue;
                }
                if (filesByKey.count(info.key)) {
                    diags.error("KOMPOU1101", f.where, "file id '" + info.key + "' is used twice",
                                "Give one of the files an explicit unique `id`.");
                    continue;
                }
                fileInfo[&f] = info;
                filesByKey[info.key] = info;
            }
        }
    }

    std::string registryRootName(ir::RegistryRoot r) {
        switch (r) {
        case ir::RegistryRoot::HKCR: return "HKCR";
        case ir::RegistryRoot::HKCU: return "HKCU";
        case ir::RegistryRoot::HKLM: return "HKLM";
        case ir::RegistryRoot::HKU: return "HKU";
        case ir::RegistryRoot::HKMU: return pkg.product.scope == ir::InstallScope::PerMachine ? "HKLM" : "HKCU";
        }
        return "?";
    }

    /// Registry.Value encoding (reference: "Registry Table", Value column).
    std::optional<std::string> encodeRegistryValue(const ir::RegistryValue& r, std::string& name) {
        name = r.name.value_or("");
        if (r.type == "string") {
            if (!r.value.empty() && r.value[0] == '#') return "#" + r.value;  // "##..." = literal '#'
            return r.value;
        }
        if (r.type == "expandString") return "#%" + r.value;
        if (r.type == "integer") return "#" + r.value;
        if (r.type == "binary") return "#x" + r.value;
        if (r.type == "multiString") {
            std::string v = "[~]";
            for (auto& s : r.multi) v += s + "[~]";
            return v;
        }
        if (r.type == "createKey") { name = "+"; return std::nullopt; }
        if (r.type == "createAndRemoveKey") { name = "*"; return std::nullopt; }
        if (r.type == "removeKeyOnUninstall") { name = "-"; return std::nullopt; }
        return r.value;
    }

    void components() {
        if (!pkg.components.empty() && pkg.features.empty())
            diags.error("KOMPOU1030", "features", "there are components but no features",
                        "Add a feature, e.g. features: { Main: { title: \"Main\" } }, and reference it from each component.");

        std::set<std::string> componentIds, guids;
        auto& tComp = db.table("Component");
        auto& tFC = db.table("FeatureComponents");

        for (auto& c : pkg.components) {
            const std::string& w = c.where;
            if (!isMsiIdentifier(c.id)) {
                diags.error("KOMPOU1031", w, "component id '" + c.id + "' is not a valid identifier",
                            "Use letters, digits, '_' and '.', starting with a letter or '_' (max 72 chars).");
                continue;
            }
            if (!componentIds.insert(c.id).second) {
                diags.error("KOMPOU1032", w, "component '" + c.id + "' is defined twice", "Rename one of them.");
                continue;
            }
            if (!isKnownDirectory(c.directory)) {
                if (macFolder("KOMPOU1033", w + ".directory", "directory '" + c.directory + "'", "directory", c.directory)) continue;
                diags.error("KOMPOU1033", w + ".directory", "directory '" + c.directory + "' does not exist",
                            "Define it under `directories` or use a standard folder id.");
                continue;
            }
            referenceDir(c.directory);
            if (c.features.empty())
                diags.error("KOMPOU1034", w + ".feature", "component '" + c.id + "' is not part of any feature",
                            "Add `feature: \"<FeatureId>\"` (every component must belong to a feature, ICE21).");
            for (auto& f : c.features) {
                if (!featureIds.count(f))
                    diags.error("KOMPOU1035", w + ".feature", "feature '" + f + "' does not exist",
                                "Use one of the ids defined under `features`.");
                else
                    tFC.add({{"Feature_", f}, {"Component_", c.id}}, w);
            }

            // ---- key path (component rule: exactly one key path per component)
            int marked = 0;
            for (auto& f : c.files) marked += f.keyPath;
            for (auto& r : c.registry) marked += r.keyPath;
            if (marked > 1) {
                diags.error("KOMPOU1036", w, "component '" + c.id + "' marks " + std::to_string(marked) + " key paths",
                            "A component has exactly one key path. Keep `keyPath: true` on one file or registry value.");
                continue;
            }
            const ir::File* kpFile = nullptr;
            const ir::RegistryValue* kpReg = nullptr;
            for (auto& f : c.files) if (f.keyPath) kpFile = &f;
            for (auto& r : c.registry) if (r.keyPath) kpReg = &r;
            if (!kpFile && !kpReg) {
                if (c.files.size() == 1) kpFile = &c.files[0];
                else if (c.files.size() > 1) {
                    diags.error("KOMPOU1037", w,
                                "component '" + c.id + "' has " + std::to_string(c.files.size()) + " files but no key path",
                                "Mark exactly one file with `keyPath: true` (usually the main .exe/.dll), or split the\n"
                                "files into one component per file (recommended for executables and libraries).");
                    continue;
                } else if (c.registry.size() == 1) kpReg = &c.registry[0];
                else if (c.registry.size() > 1) {
                    diags.error("KOMPOU1038", w,
                                "component '" + c.id + "' has " + std::to_string(c.registry.size()) +
                                    " registry values but no key path",
                                "Mark one registry value with `keyPath: true`.");
                    continue;
                }
            }
            // The key file's id was rejected (KOMPOU1100 / KOMPOU1101): the component cannot be checked further.
            if (kpFile && !fileInfo.count(kpFile)) continue;
            bool win64 = c.win64.value_or(pkg.product.platform != ir::Platform::X86 && !in32BitLocation(c.directory));
            if (win64 && pkg.product.platform == ir::Platform::X86)
                diags.error("KOMPOU1039", w, "win64 component in an x86 package", "Remove `win64: true` or build for x64.");
            if (inProfile(c.directory) && !kpReg)
                diags.error("KOMPOU1040", w,
                            "component '" + c.id + "' installs into a per-user folder (" + directoryRoot(c.directory) +
                                ") but its key path is not a registry value",
                            "Per-user components need a HKCU registry value as key path (ICE38). Add e.g.\n"
                            "registry: [{ root: \"HKCU\", key: \"Software\\\\<Manufacturer>\\\\<Product>\", name: \"" +
                                c.id + "\", type: \"integer\", value: 1, keyPath: true }]");

            // ---- GUID (component rule: GUID follows the key path location)
            std::string componentGuid;
            std::string identity;
            if (kpFile) {
                identity = "file|" + directoryPath(c.directory) + "\\" + toLowerAscii(fileInfo.at(kpFile).longName);
            } else if (kpReg) {
                identity = "reg|" + registryRootName(kpReg->root) + "|" + toLowerAscii(kpReg->key) + "|" +
                           toLowerAscii(kpReg->name.value_or("")) + "|" + (win64 ? "64" : "32");
            } else {
                identity = "dir|" + directoryPath(c.directory) + "|" + c.id;
            }
            if (c.guid) {
                if (c.guid->empty()) componentGuid = "";
                else if (auto g = normalizeGuid(*c.guid)) componentGuid = *g;
                else diags.error("KOMPOU1041", w + ".guid", "'" + *c.guid + "' is not a GUID",
                                 "Remove `guid` to let Kompou derive a stable one, or use \"{XXXXXXXX-XXXX-XXXX-XXXX-XXXXXXXXXXXX}\".");
            } else {
                componentGuid = formatGuid(uuidV5(kKompouNamespace, "kompou-component|" + toUpperAscii(pkg.product.upgradeCode) + "|" + identity));
                // A file shared with other products must have the same component GUID in all of them,
                // but the derived GUID depends on this product's upgradeCode.
                if (c.sharedDllRefCount)
                    diags.warning("KOMPOU1046", w,
                                  "component '" + c.id + "' is shared (sharedDllRefCount) but its GUID is derived from this product's upgradeCode",
                                  "Every product that installs the shared file must use the same component GUID. Generate one with\n"
                                  "`kompou guid`, set guid: \"{...}\" on this component and use the same component (GUID, folder,\n"
                                  "file name and key path) in the other products. See \"Shared components\" in docs/definition.md.");
            }
            if (!componentGuid.empty() && !guids.insert(componentGuid).second)
                diags.error("KOMPOU1042", w, "component '" + c.id + "' has the same GUID as another component",
                            "Two components share a key path location. Each resource must belong to exactly one component.");

            // Component.Attributes (reference: "Component Table").
            int attrs = 0;
            if (kpReg) attrs |= 4;                 // msidbComponentAttributesRegistryKeyPath
            if (c.sharedDllRefCount) attrs |= 8;   // msidbComponentAttributesSharedDllRefCount
            if (c.permanent) attrs |= 16;          // msidbComponentAttributesPermanent
            if (c.transitive) attrs |= 64;         // msidbComponentAttributesTransitive
            if (c.neverOverwrite) attrs |= 128;    // msidbComponentAttributesNeverOverwrite
            if (win64) attrs |= 256;               // msidbComponentAttributes64bit

            std::string keyPath;
            if (kpFile) keyPath = fileInfo.at(kpFile).key;

            // ---- files
            auto& tFile = db.table("File");
            for (auto& f : c.files) {
                auto it = fileInfo.find(&f);
                if (it == fileInfo.end()) continue;
                auto& info = it->second;
                std::error_code ec;
                if (!fs::is_regular_file(fs::u8path(f.source), ec)) {
                    diags.error("KOMPOU1043", f.where, "source file not found: " + f.source,
                                "Paths are relative to the directory of installer.ts. Build the file first or fix `source`.");
                    continue;
                }
                if (!isValidLongName(info.longName)) {
                    diags.error("KOMPOU1044", f.where, "'" + info.longName + "' is not a valid file name",
                                "Use `name` to give the installed file a valid name.");
                    continue;
                }
                auto size = fs::file_size(fs::u8path(f.source), ec);
                if (size > 0x7FFFFFFF) {
                    diags.error("KOMPOU1045", f.where, "file is larger than 2 GB: " + f.source,
                                "Windows Installer File.FileSize is a signed 32-bit value; split the file.");
                    continue;
                }
                // File.Attributes (reference: "File Table").
                int fattrs = 0;
                if (f.readOnly) fattrs |= 1;
                if (f.hidden) fattrs |= 2;
                if (f.system) fattrs |= 4;
                if (f.vital) fattrs |= 512;
                int seq = ++fileSequence;
                Row& r = tFile.add({{"File", info.key},
                                    {"Component_", c.id},
                                    {"FileName", scopes[c.directory].makeFilename(info.longName, f.shortName)},
                                    {"FileSize", int(size)},
                                    {"Attributes", fattrs},
                                    {"Sequence", seq}},
                                   f.where);
                if (auto v = readFileVersion(f.source)) {
                    r[4] = v->version;
                    r[5] = v->language;
                } else {
                    // Unversioned files get a hash so repairs/upgrades can skip unchanged files
                    // (reference: "MsiFileHash Table").
                    MSIFILEHASHINFO hash{sizeof(MSIFILEHASHINFO)};
                    if (MsiGetFileHashW(widen(f.source).c_str(), 0, &hash) == ERROR_SUCCESS)
                        db.table("MsiFileHash")
                            .add({{"File_", info.key}, {"Options", 0}, {"HashPart1", int(hash.dwData[0])},
                                  {"HashPart2", int(hash.dwData[1])}, {"HashPart3", int(hash.dwData[2])},
                                  {"HashPart4", int(hash.dwData[3])}});
                }
                out.cabEntries.push_back({f.source, info.key, uint64_t(size)});
                lockPermissions("File", info.key, f.permissions, f.where + ".permissions");
                // Font table (reference: "Font Table"): RegisterFonts registers the installed file.
                if (f.font) {
                    if (c.directory != "FontsFolder")
                        diags.error("KOMPOU1180", f.where + ".font", "font '" + info.longName + "' is not installed into FontsFolder",
                                    "Windows registers fonts from its Fonts folder only: put the font in its own component\n"
                                    "with directory: \"FontsFolder\".");
                    else if (pkg.product.scope != ir::InstallScope::PerMachine)
                        diags.error("KOMPOU1181", f.where + ".font", "fonts need a per-machine package",
                                    "FontsFolder is the Windows Fonts folder, which only administrators can change; use scope: \"perMachine\".");
                    Row& fr = db.table("Font").add({{"File_", info.key}}, f.where);
                    if (!f.fontTitle.empty()) fr[1] = f.fontTitle;
                }
                needs.files = true;
            }

            // ---- registry
            for (size_t i = 0; i < c.registry.size(); ++i) {
                auto& r = c.registry[i];
                std::string id = r.id.empty() ? limitId(c.id + ".reg" + std::to_string(i)) : r.id;
                if (r.key.empty() || r.key.front() == '\\' || r.key.back() == '\\') {
                    diags.error("KOMPOU1050", r.where, "registry key '" + r.key + "' is invalid",
                                "Give the key without the root and without leading/trailing backslashes,\n"
                                "e.g. key: \"Software\\\\Example\\\\App\" with root: \"HKLM\".");
                    continue;
                }
                std::string name;
                auto value = encodeRegistryValue(r, name);
                Row& row = db.table("Registry").add({{"Registry", id}, {"Root", int(r.root)}, {"Key", r.key},
                                                     {"Component_", c.id}},
                                                    r.where);
                if (!name.empty()) row[3] = name;
                if (value) row[4] = *value;
                lockPermissions("Registry", id, r.permissions, r.where + ".permissions");
                if (&r == kpReg) {
                    if (!value) {
                        diags.error("KOMPOU1051", r.where, "a key-only registry entry cannot be a key path",
                                    "Use a registry value (type string/integer) as key path.");
                    }
                    keyPath = id;
                }
                needs.registry = true;
            }

            // ---- registry values and keys removed on install (reference: "RemoveRegistry Table")
            for (size_t i = 0; i < c.removeRegistry.size(); ++i) {
                auto& r = c.removeRegistry[i];
                if (r.key.empty() || r.key.front() == '\\' || r.key.back() == '\\') {
                    diags.error("KOMPOU1050", r.where, "registry key '" + r.key + "' is invalid",
                                "Give the key without the root and without leading/trailing backslashes,\n"
                                "e.g. key: \"Software\\\\Example\\\\Old\" with root: \"HKLM\".");
                    continue;
                }
                if (r.name && (*r.name == "-" || *r.name == "+" || *r.name == "*")) {
                    diags.error("KOMPOU1052", r.where + ".name", "'" + *r.name + "' is not a value name",
                                "Omit `name` to remove the whole key, give \"\" for its (Default) value, or the name of a value.");
                    continue;
                }
                std::string id = r.id.empty() ? limitId(c.id + ".rmreg" + std::to_string(i)) : r.id;
                Row& row = db.table("RemoveRegistry").add({{"RemoveRegistry", id}, {"Root", int(r.root)}, {"Key", r.key},
                                                           {"Component_", c.id}},
                                                          r.where);
                // Name: "-" removes the key with all its values and subkeys; null removes the (Default) value.
                if (!r.name) row[3] = std::string("-");
                else if (!r.name->empty()) row[3] = *r.name;
            }

            // ---- shortcuts
            for (size_t i = 0; i < c.shortcuts.size(); ++i) {
                auto& s = c.shortcuts[i];
                std::string id = s.id.empty() ? limitId(c.id + ".lnk" + std::to_string(i)) : s.id;
                if (!isKnownDirectory(s.directory)) {
                    // A .pkg has no shortcuts (KOMPOU1705): the fix is a folder of Windows, not another target.
                    if (kompou::pkg::findMacFolder(s.directory)) {
                        diags.error("KOMPOU1060", s.where + ".directory",
                                    "directory '" + s.directory + "' is a folder of macOS, and shortcuts are for Windows only",
                                    "Use ProgramMenuFolder, DesktopFolder or one of your `directories`. In a definition for macOS too, leave\n"
                                    "the shortcuts out there: shortcuts: target() === \"msi\" ? [...] : undefined.");
                        continue;
                    }
                    diags.error("KOMPOU1060", s.where + ".directory", "directory '" + s.directory + "' does not exist",
                                "Define it under `directories` or use a standard folder (ProgramMenuFolder, DesktopFolder).");
                    continue;
                }
                referenceDir(s.directory);
                std::string target = s.target;
                if (!s.targetFile.empty()) {
                    auto fit = filesByKey.find(s.targetFile);
                    if (fit == filesByKey.end()) {
                        diags.error("KOMPOU1061", s.where + ".target", "file '" + s.targetFile + "' does not exist",
                                    "Use the id of a file in this package (a single-file component's file id is the component id).");
                        continue;
                    }
                    // Same component: "[#FileKey]". Otherwise the directory form avoids ICE69
                    // (cross-component file reference in a formatted string).
                    target = fit->second.component == c.id ? "[#" + s.targetFile + "]"
                                                           : "[" + fit->second.directory + "]" + fit->second.longName;
                }
                if (target.empty()) {
                    diags.error("KOMPOU1062", s.where, "shortcut '" + s.name + "' has no target",
                                "Set `target: { file: \"<FileId>\" }` or a formatted path such as \"[INSTALLFOLDER]app.exe\".");
                    continue;
                }
                int show = 1;
                if (s.show == "maximized") show = 3;
                else if (s.show == "minimized") show = 7;
                Row& row = db.table("Shortcut").add(
                    {{"Shortcut", id}, {"Directory_", s.directory}, {"Name", scopes[s.directory].makeFilename(s.name, s.shortName)},
                     {"Component_", c.id}, {"Target", target}, {"ShowCmd", show}},
                    s.where);
                if (!s.arguments.empty()) row[5] = s.arguments;
                if (!s.description.empty()) row[6] = s.description;
                if (!s.icon.empty()) {
                    row[8] = s.icon;
                    row[9] = s.iconIndex;
                }
                if (!s.workingDirectory.empty()) row[11] = s.workingDirectory;
                needs.shortcuts = true;
            }

            // ---- remove files / folders
            for (size_t i = 0; i < c.removeFiles.size(); ++i) {
                auto& rf = c.removeFiles[i];
                if (!isKnownDirectory(rf.directory)) {
                    diags.error("KOMPOU1070", rf.where, "directory '" + rf.directory + "' does not exist",
                                "Use a directory id from `directories` or a standard folder.");
                    continue;
                }
                referenceDir(rf.directory);
                int mode = rf.on == "install" ? 1 : rf.on == "both" ? 3 : 2;  // RemoveFile.InstallMode
                std::string id = rf.id.empty() ? limitId(c.id + ".rm" + std::to_string(i)) : rf.id;
                Row& row = db.table("RemoveFile").add(
                    {{"FileKey", id}, {"Component_", c.id}, {"DirProperty", rf.directory}, {"InstallMode", mode}}, rf.where);
                if (!rf.name.empty()) row[2] = rf.name;
                else removedFolders.insert(rf.directory);
                needs.removeFiles = true;
            }

            // ---- create folders
            for (auto& cf : c.createFolders) {
                if (!isKnownDirectory(cf.directory)) {
                    if (macFolder("KOMPOU1071", cf.where, "directory '" + cf.directory + "'", "createFolders", cf.directory)) continue;
                    diags.error("KOMPOU1071", cf.where, "directory '" + cf.directory + "' does not exist",
                                "Use a directory id from `directories`.");
                    continue;
                }
                referenceDir(cf.directory);
                db.table("CreateFolder").add({{"Directory_", cf.directory}, {"Component_", c.id}}, cf.where);
                lockPermissions("CreateFolder", cf.directory, cf.permissions, cf.where + ".permissions");
            }
            // ICE18: a component whose key path is its directory must create that directory.
            if (!kpFile && !kpReg) {
                bool listed = false;
                for (auto& cf : c.createFolders) listed |= cf.directory == c.directory;
                if (!listed) db.table("CreateFolder").add({{"Directory_", c.directory}, {"Component_", c.id}}, w);
            }

            // ---- environment
            for (size_t i = 0; i < c.environment.size(); ++i) {
                auto& e = c.environment[i];
                // Environment.Name prefixes (reference: "Environment Table"):
                // '=' set during install, '-' remove on uninstall, '*' system variable.
                std::string name = "=";
                if (e.removeOnUninstall) name += "-";
                if (e.system) name += "*";
                name += e.name;
                std::string value = e.value;
                if (e.part == "last") value = "[~];" + value;
                else if (e.part == "first") value = value + ";[~]";
                std::string id = e.id.empty() ? limitId(c.id + ".env" + std::to_string(i)) : e.id;
                db.table("Environment").add({{"Environment", id}, {"Name", name}, {"Value", value}, {"Component_", c.id}}, e.where);
                needs.environment = true;
            }

            std::string keyFileName = kpFile ? fileInfo.at(kpFile).longName : std::string();
            std::string feature = c.features.empty() ? std::string() : c.features[0];
            services(c, kpFile != nullptr, keyFileName);
            iniFiles(c);
            extensions(c, kpFile != nullptr, feature);
            classes(c, kpFile != nullptr, feature);
            typeLibs(c, kpFile != nullptr, feature);
            duplicateFiles(c);
            moveFiles(c);

            Row& row = tComp.add({{"Component", c.id}, {"Directory_", c.directory}, {"Attributes", attrs}}, w);
            if (!componentGuid.empty()) row[1] = componentGuid;
            if (!c.condition.empty()) row[4] = c.condition;
            if (!keyPath.empty()) row[5] = keyPath;
        }
        if (db.has("CreateFolder")) needs.createFolders = true;
    }

    // ---- MsiLockPermissionsEx (reference: "MsiLockPermissionsEx Table", "Security Descriptor String Format")
    void lockPermissions(const std::string& table, const std::string& object, const std::string& sddl, const std::string& where) {
        if (sddl.empty()) return;
        // Formatted SDDL ([PROPERTY]) can only be checked at install time.
        if (sddl.find('[') == std::string::npos) {
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(widen(sddl).c_str(), SDDL_REVISION_1, &sd, nullptr)) {
                diags.error("KOMPOU1170", where, "'" + sddl + "' is not a valid security descriptor (SDDL), error " +
                                                    std::to_string(GetLastError()),
                            "Write it in the Security Descriptor String Format, e.g.\n"
                            "\"D:(A;OICI;FA;;;SY)(A;OICI;FA;;;BA)(A;OICI;0x1301bf;;;BU)\"\n"
                            "(SYSTEM and Administrators: full control; Users: modify). See docs/definition.md#permissions.");
                return;
            }
            if (table == "Registry" && usersMayWriteKey(sd)) writableKeys.insert(object);
            LocalFree(sd);
            // A protected DACL ("D:P...") does not inherit from the folder. Without SYSTEM in it, the
            // installer (which runs as LocalSystem) cannot repair or remove the object any more.
            auto d = sddl.find("D:");
            if (d != std::string::npos) {
                auto flagsEnd = sddl.find_first_of("(", d);
                std::string flags = sddl.substr(d + 2, flagsEnd == std::string::npos ? std::string::npos : flagsEnd - d - 2);
                if (flags.find('P') != std::string::npos && sddl.find(";SY)") == std::string::npos &&
                    sddl.find(";S-1-5-18)") == std::string::npos)
                    diags.warning("KOMPOU1171", where, "the protected DACL of '" + sddl + "' gives SYSTEM no access",
                                  "Windows Installer runs as LocalSystem; without access it cannot repair, upgrade or remove\n"
                                  "this object. Add (A;OICI;FA;;;SY), or drop the P flag to keep the inherited permissions.");
            }
        }
        db.table("MsiLockPermissionsEx")
            .add({{"MsiLockPermissionsEx", limitId("perm." + object + (table == "File" ? "" : "." + table))},
                  {"LockObject", object},
                  {"Table", table},
                  {"SDDLText", sddl}},
                 where);
    }

    // A registry key gets the descriptor of the Registry row that opens it first, and Windows Installer
    // does not open it in the order of the definition (the rows are in the order of their string ids:
    // in samples/12-permissions.ts the key path value came before the createKey entry, and the key got
    // no descriptor). The definition puts `permissions` on one entry per key (docs/definition.md), so
    // every other row of the same root and key gets the same descriptor.
    void registryKeyPermissions() {
        if (!db.has("Registry") || !db.has("MsiLockPermissionsEx")) return;
        auto& locks = db.table("MsiLockPermissionsEx");
        std::map<std::string, size_t> lockOf;  // Registry id -> its MsiLockPermissionsEx row
        for (size_t i = 0; i < locks.rows.size(); ++i)
            if (cellToString(locks.rows[i][2]) == "Registry") lockOf.emplace(cellToString(locks.rows[i][1]), i);
        auto& reg = db.table("Registry");
        auto keyOf = [](const Row& r) { return cellToString(r[1]) + "|" + toLowerAscii(cellToString(r[2])); };
        std::map<std::string, size_t> keyLock;  // root|key -> the first descriptor given for that key
        for (auto& r : reg.rows) {
            auto it = lockOf.find(cellToString(r[0]));
            if (it != lockOf.end()) keyLock.emplace(keyOf(r), it->second);
        }
        std::vector<std::pair<std::string, size_t>> added;  // Registry id, the lock row to copy
        for (auto& r : reg.rows) {
            auto id = cellToString(r[0]);
            auto k = keyLock.find(keyOf(r));
            if (k != keyLock.end() && !lockOf.count(id)) added.emplace_back(id, k->second);
        }
        for (auto& [id, from] : added) {
            Row copy = locks.rows[from];
            std::string origin = locks.rowOrigins[from];
            copy[0] = limitId("perm." + id + ".Registry");
            copy[1] = id;
            locks.addRow(std::move(copy), std::move(origin));
        }
        for (auto& [id, from] : added) lockOf.emplace(id, from);
        keysAbove(lockOf);
    }

    // Windows Installer creates the keys that are missing above a key with the descriptor of that key (measured on
    // Windows 11). A settings key that users may write then opens the vendor's key above it, with the settings of the
    // vendor's other products. A key above with a descriptor of its own gets that one.
    void keysAbove(const std::map<std::string, size_t>& lockOf) {
        if (writableKeys.empty()) return;
        std::map<std::string, bool> component64;
        for (auto& r : db.table("Component").rows) component64[cellToString(r[0])] = (std::atoi(cellToString(r[3]).c_str()) & 256) != 0;
        // The key below HKEY_LOCAL_MACHINE, in lower case; "" for the keys of a user, which are theirs anyway.
        auto machineKey = [&](const Row& r) -> std::string {
            auto key = toLowerAscii(cellToString(r[2]));
            switch (std::atoi(cellToString(r[1]).c_str())) {
            case int(ir::RegistryRoot::HKLM): return key;
            case int(ir::RegistryRoot::HKMU): return pkg.product.scope == ir::InstallScope::PerUser ? std::string() : key;
            case int(ir::RegistryRoot::HKCR): return pkg.product.scope == ir::InstallScope::PerUser ? std::string() : "software\\classes\\" + key;
            default: return {};
            }
        };
        auto view = [&](const Row& r) { return component64[cellToString(r[5])] ? std::string("64|") : std::string("32|"); };
        auto& reg = db.table("Registry");
        std::set<std::string> ownDescriptor, reported;
        for (auto& r : reg.rows)
            if (lockOf.count(cellToString(r[0]))) ownDescriptor.insert(view(r) + machineKey(r));
        for (size_t i = 0; i < reg.rows.size(); ++i) {
            auto& r = reg.rows[i];
            if (!writableKeys.count(cellToString(r[0]))) continue;
            // `shown`: as the definition writes it, without the Software\Classes of HKCR.
            const std::string shown = cellToString(r[2]);
            const int root = std::atoi(cellToString(r[1]).c_str());
            // Before the keys of a user are left out: those of policies are not theirs.
            if (root != int(ir::RegistryRoot::HKCR) && keyOfPolicies(toLowerAscii(shown))) {
                if (reported.insert(view(r) + std::to_string(root) + "|" + toLowerAscii(shown)).second)
                    diags.warning("KOMPOU1174", reg.rowOrigins[i] + ".permissions", "users may change '" + shown + "', where administrators set policies",
                                  "Users could undo what an administrator has set there, or set policies themselves. Windows lets users only read\n"
                                  "these keys, also those in HKCU. Leave out `permissions`, also for the policies of your own programs, and put what\n"
                                  "users may change under Software\\<your company>\\<your product> (HKLM or HKCU).");
                continue;
            }
            const auto key = machineKey(r);
            if (key.empty() || !reported.insert(view(r) + key).second) continue;
            // Not the advice below: a descriptor of the package on the keys above would replace the one of a product of that
            // company, or of Windows, that is there.
            if (keyOfCompanyInWindows(key)) {
                diags.warning("KOMPOU1173", reg.rowOrigins[i] + ".permissions",
                              "users may change '" + shown + "', but the key of this company may not be your own",
                              "Every new Windows has a key of this company, and products of others may keep their settings for all users there.\n"
                              "Put what users may change under a key of your own (HKLM Software\\<your company>\\<your product>) or under HKCU.\n"
                              "If this is your company: open only the key of your product, and give the keys of your own above it, but not the\n"
                              "key of the company, a `createKey` entry with permissions that are read-only for users.");
                continue;
            }
            const size_t prefix = key.size() - shown.size();
            std::vector<std::string> open;
            for (size_t at = key.find('\\', prefix); at != std::string::npos; at = key.find('\\', at + 1)) {
                auto above = key.substr(0, at);
                if (!keyOfWindows(above) && !ownDescriptor.count(view(r) + above)) open.push_back(shown.substr(0, at - prefix));
            }
            if (open.empty()) continue;
            const std::string rootName = root == int(ir::RegistryRoot::HKLM) ? "HKLM" : root == int(ir::RegistryRoot::HKCR) ? "HKCR" : "HKMU";
            std::string names, entries;
            for (auto& k : open) {
                names += (names.empty() ? "'" : ", '") + k + "'";
                entries += "\n  { root: \"" + rootName + "\", key: \"" + replaceAll(k, "\\", "\\\\") +
                           "\", type: \"createKey\", permissions: \"D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;BU)\" },";
            }
            entries.pop_back();
            diags.warning("KOMPOU1172", reg.rowOrigins[i] + ".permissions",
                          "users may change '" + shown + "', and also " + names + " when Windows Installer has to create " +
                              (open.size() == 1 ? "it" : "them"),
                          "Windows Installer creates the missing keys above with the same permissions, so users could change the\n"
                          "settings of your other products there. Give them permissions of their own, read-only for users:" + entries);
        }
    }

    bool iconDefined(const std::string& id) const {
        for (auto& [k, path] : pkg.msi.icons)
            if (k == id) return true;
        return false;
    }

    // ---- ServiceInstall / ServiceControl / MsiServiceConfig (reference: "ServiceInstall Table",
    //      "ServiceControl Table", "MsiServiceConfig Table")
    void services(const ir::Component& c, bool hasKeyFile, const std::string& keyFileName) {
        for (size_t i = 0; i < c.services.size(); ++i) {
            auto& s = c.services[i];
            if (!hasKeyFile) {
                diags.error("KOMPOU1110", s.where,
                            "component '" + c.id + "' installs a service but its key path is not a file",
                            "The service executable must be the component's key path: put the .exe in `file`\n"
                            "(or mark it with keyPath: true) in the same component as `services`.");
                return;
            }
            if (pkg.product.scope != ir::InstallScope::PerMachine) {
                diags.error("KOMPOU1111", s.where, "services cannot be installed by a per-user package",
                            "Installing a Windows service needs administrator rights; use scope: \"perMachine\".");
                return;
            }
            if (s.name.empty()) continue;
            std::string id = s.id.empty() ? limitId(c.id + ".svc" + std::to_string(i)) : s.id;
            // ServiceInstall.ServiceType / StartType / ErrorControl bits.
            int type = s.type == "shareProcess" ? 0x20 : 0x10;  // SERVICE_WIN32_SHARE_PROCESS / OWN_PROCESS
            if (s.interactive) type |= 0x100;                    // SERVICE_INTERACTIVE_PROCESS
            int start = s.start == "demand" ? 3 : s.start == "disabled" ? 4 : 2;  // SERVICE_DEMAND/DISABLED/AUTO_START
            int error = s.errorControl == "ignore" ? 0 : s.errorControl == "critical" ? 3 : 1;
            if (s.vital) error |= 0x8000;  // msidbServiceInstallErrorControlVital
            Row& r = db.table("ServiceInstall").add({{"ServiceInstall", id},
                                                     {"Name", s.name},
                                                     {"DisplayName", s.displayName.empty() ? s.name : s.displayName},
                                                     {"ServiceType", type},
                                                     {"StartType", start},
                                                     {"ErrorControl", error},
                                                     {"Component_", c.id}},
                                                    s.where);
            auto& def = db.tables.at("ServiceInstall").def;
            auto set = [&](const char* col, const std::string& v) {
                if (!v.empty()) r[size_t(def.columnIndex(col))] = v;
            };
            if (!s.dependencies.empty()) set("Dependencies", join(s.dependencies, "[~]") + "[~][~]");
            set("StartName", s.account);
            set("Password", s.password);
            set("Arguments", s.arguments);
            set("Description", s.description);

            // ServiceControl.Event bits.
            auto bits = [](const std::string& on, int installBit, int uninstallBit) {
                return (on == "install" || on == "both" ? installBit : 0) | (on == "uninstall" || on == "both" ? uninstallBit : 0);
            };
            std::string startOn = s.startOn.value_or(s.start == "auto" || s.start == "delayedAuto" ? "install" : "none");
            int event = bits(startOn, 1, 16) | bits(s.stopOn, 2, 32) | bits(s.removeOn, 8, 128);
            if (event)
                db.table("ServiceControl").add({{"ServiceControl", limitId(id + ".ctl")},
                                                {"Name", s.name},
                                                {"Event", event},
                                                {"Wait", s.wait ? 1 : 0},
                                                {"Component_", c.id}},
                                               s.where);
            lockPermissions("ServiceInstall", id, s.permissions, s.where + ".permissions");
            if (s.start == "delayedAuto")
                // ConfigType 3 = SERVICE_CONFIG_DELAYED_AUTO_START_INFO; Event 1|2|4 = install, reinstall, uninstall.
                db.table("MsiServiceConfig").add({{"MsiServiceConfig", limitId(id + ".delayed")},
                                                  {"Name", s.name},
                                                  {"Event", 1},
                                                  {"ConfigType", 3},
                                                  {"Argument", std::string("1")},
                                                  {"Component_", c.id}},
                                                 s.where);
            (void)keyFileName;
        }
    }

    // ---- IniFile (reference: "IniFile Table")
    std::map<std::string, std::string> iniFileNames;  // dir|file -> Filename column value
    void iniFiles(const ir::Component& c) {
        for (size_t i = 0; i < c.iniFiles.size(); ++i) {
            auto& e = c.iniFiles[i];
            if (!isKnownDirectory(e.directory)) {
                diags.error("KOMPOU1120", e.where + ".directory", "directory '" + e.directory + "' does not exist",
                            "Use a directory id from `directories` or a standard folder.");
                continue;
            }
            if (!isValidLongName(e.file)) {
                diags.error("KOMPOU1121", e.where + ".file", "'" + e.file + "' is not a valid file name",
                            "Give the .ini file name only, e.g. file: \"app.ini\", and the folder in `directory`.");
                continue;
            }
            referenceDir(e.directory);
            auto cacheKey = e.directory + "|" + toLowerAscii(e.file);
            auto it = iniFileNames.find(cacheKey);
            if (it == iniFileNames.end())
                it = iniFileNames.emplace(cacheKey, scopes[e.directory].makeFilename(e.file)).first;
            int action = e.action == "create" ? 1 : e.action == "addTag" ? 3 : 0;  // msidbIniFileAction*
            std::string id = e.id.empty() ? limitId(c.id + ".ini" + std::to_string(i)) : e.id;
            db.table("IniFile").add({{"IniFile", id},
                                     {"FileName", it->second},
                                     {"DirProperty", e.directory},
                                     {"Section", e.section},
                                     {"Key", e.key},
                                     {"Value", e.value},
                                     {"Action", action},
                                     {"Component_", c.id}},
                                    e.where);
        }
    }

    // ---- Extension / ProgId / Verb / MIME (reference: "Extension Table", "ProgId Table", "Verb Table",
    //      "MIME Table"). Windows Installer writes HKCR (per-machine) or HKCU\Software\Classes (per-user).
    std::set<std::string> progIds, extensionKeys, mimeTypes;
    void addProgId(const std::string& progId, const std::string& parent, const std::string& clsid,
                   const std::string& description, const std::string& icon, int iconIndex, const std::string& where) {
        if (!progIds.insert(progId).second) {
            diags.error("KOMPOU1132", where, "ProgId '" + progId + "' is defined twice",
                        "Each ProgId belongs to exactly one extension or class.");
            return;
        }
        Row& r = db.table("ProgId").add({{"ProgId", progId}}, where);
        auto& def = db.tables.at("ProgId").def;
        if (!parent.empty()) r[size_t(def.columnIndex("ProgId_Parent"))] = parent;
        if (!clsid.empty()) r[size_t(def.columnIndex("Class_"))] = clsid;
        if (!description.empty()) r[size_t(def.columnIndex("Description"))] = description;
        if (!icon.empty()) {
            if (!iconDefined(icon))
                diags.error("KOMPOU1133", where + ".icon", "icon '" + icon + "' is not defined", "Add it under `icons`.");
            r[size_t(def.columnIndex("Icon_"))] = icon;
            r[size_t(def.columnIndex("IconIndex"))] = iconIndex;
        }
    }

    void extensions(const ir::Component& c, bool hasKeyFile, const std::string& feature) {
        for (auto& x : c.extensions) {
            if (!hasKeyFile) {
                diags.error("KOMPOU1130", x.where,
                            "component '" + c.id + "' registers a file extension but its key path is not a file",
                            "The program that opens the files must be the component's key path (`file`).");
                return;
            }
            if (x.extension.empty() || x.extension.find_first_of("\\/:*?\"<>| .") != std::string::npos) {
                diags.error("KOMPOU1131", x.where + ".extension", "'" + x.extension + "' is not a valid extension",
                            "Give the extension without the dot, e.g. extension: \"mydoc\".");
                continue;
            }
            if (!extensionKeys.insert(toLowerAscii(x.extension)).second) {
                diags.error("KOMPOU1134", x.where, "extension '" + x.extension + "' is registered twice",
                            "Register each extension in one component only.");
                continue;
            }
            if (!x.progId.empty()) addProgId(x.progId, {}, {}, x.description, x.icon, x.iconIndex, x.where);
            else if (!x.icon.empty() || !x.description.empty())
                diags.error("KOMPOU1135", x.where, "`description` and `icon` need a `progId`",
                            "Add progId: \"<Vendor>.<Type>\"; the description and icon are stored on the ProgId.");
            Row& r = db.table("Extension").add({{"Extension", x.extension}, {"Component_", c.id}, {"Feature_", feature}}, x.where);
            auto& def = db.tables.at("Extension").def;
            if (!x.progId.empty()) r[size_t(def.columnIndex("ProgId_"))] = x.progId;
            if (!x.contentType.empty()) {
                r[size_t(def.columnIndex("MIME_"))] = x.contentType;
                if (mimeTypes.insert(x.contentType).second)
                    db.table("MIME").add({{"ContentType", x.contentType}, {"Extension_", x.extension}}, x.where);
            }
            for (size_t i = 0; i < x.verbs.size(); ++i) {
                auto& v = x.verbs[i];
                Row& vr = db.table("Verb").add({{"Extension_", x.extension}, {"Verb", v.verb}, {"Sequence", int(i + 1)}}, v.where);
                auto& vdef = db.tables.at("Verb").def;
                if (!v.command.empty()) vr[size_t(vdef.columnIndex("Command"))] = v.command;
                if (!v.argument.empty()) vr[size_t(vdef.columnIndex("Argument"))] = v.argument;
            }
        }
    }

    // ---- Class (+ ProgId) (reference: "Class Table")
    void classes(const ir::Component& c, bool hasKeyFile, const std::string& feature) {
        for (auto& k : c.classes) {
            if (!hasKeyFile) {
                diags.error("KOMPOU1140", k.where, "component '" + c.id + "' registers a COM class but its key path is not a file",
                            "The COM server (.dll for inprocServer32, .exe for localServer32) must be the component's key path.");
                return;
            }
            if (k.clsid.empty()) continue;
            std::string context = k.context == "localServer32" ? "LocalServer32" : "InprocServer32";
            Row& r = db.table("Class").add({{"CLSID", k.clsid}, {"Context", context}, {"Component_", c.id}, {"Feature_", feature}},
                                           k.where);
            auto& def = db.tables.at("Class").def;
            if (!k.description.empty()) r[size_t(def.columnIndex("Description"))] = k.description;
            if (!k.argument.empty()) r[size_t(def.columnIndex("Argument"))] = k.argument;
            if (!k.icon.empty()) {
                if (!iconDefined(k.icon))
                    diags.error("KOMPOU1141", k.where + ".icon", "icon '" + k.icon + "' is not defined", "Add it under `icons`.");
                r[size_t(def.columnIndex("Icon_"))] = k.icon;
                r[size_t(def.columnIndex("IconIndex"))] = k.iconIndex;
            }
            if (!k.progId.empty()) {
                r[size_t(def.columnIndex("ProgId_Default"))] = k.progId;
                addProgId(k.progId, {}, k.clsid, k.description, {}, 0, k.where);
                if (!k.versionIndependentProgId.empty())
                    addProgId(k.versionIndependentProgId, k.progId, {}, k.description, {}, 0, k.where);
            } else if (!k.versionIndependentProgId.empty()) {
                diags.error("KOMPOU1142", k.where, "versionIndependentProgId needs progId",
                            "Set progId (e.g. \"Vendor.Object.1\") and versionIndependentProgId (\"Vendor.Object\").");
            }
            if (!k.threadingModel.empty()) {
                if (context != "InprocServer32") {
                    diags.error("KOMPOU1143", k.where + ".threadingModel", "threadingModel only applies to inprocServer32",
                                "Remove threadingModel for out-of-process (localServer32) servers.");
                    continue;
                }
                // The Class table has no ThreadingModel column; it is a value under the InprocServer32 key.
                std::string model = k.threadingModel == "free" ? "Free" : k.threadingModel == "both" ? "Both"
                                  : k.threadingModel == "neutral" ? "Neutral" : "Apartment";
                db.table("Registry").add({{"Registry", limitId(c.id + ".tm." + k.clsid.substr(1, 8))},
                                          {"Root", 0},
                                          {"Key", "CLSID\\" + k.clsid + "\\InprocServer32"},
                                          {"Name", std::string("ThreadingModel")},
                                          {"Value", model},
                                          {"Component_", c.id}},
                                         k.where);
                needs.registry = true;
            }
        }
    }

    // ---- DuplicateFile (reference: "DuplicateFile Table"): DuplicateFiles copies a file of this
    //      package; RemoveDuplicateFiles removes the copy on uninstall.
    void duplicateFiles(const ir::Component& c) {
        for (size_t i = 0; i < c.duplicateFiles.size(); ++i) {
            auto& d = c.duplicateFiles[i];
            auto fit = filesByKey.find(d.file);
            if (fit == filesByKey.end()) {
                diags.error("KOMPOU1190", d.where + ".file", "file '" + d.file + "' does not exist",
                            "Use the id of a file in this package (a single-file component's file id is the component id).");
                continue;
            }
            std::string dir = d.directory.empty() ? c.directory : d.directory;
            if (!isKnownDirectory(dir)) {
                diags.error("KOMPOU1071", d.where + ".directory", "directory '" + dir + "' does not exist",
                            "Use a directory id from `directories` or a standard folder.");
                continue;
            }
            std::string name = d.name.empty() ? fit->second.longName : d.name;
            if (!isValidLongName(name)) {
                diags.error("KOMPOU1044", d.where + ".name", "'" + name + "' is not a valid file name", "Give the copy a valid file name.");
                continue;
            }
            if (dir == fit->second.directory && toLowerAscii(name) == toLowerAscii(fit->second.longName)) {
                diags.error("KOMPOU1191", d.where, "the copy of '" + d.file + "' would replace the file itself",
                            "Give the copy another `directory` or another `name`.");
                continue;
            }
            referenceDir(dir);
            std::string id = d.id.empty() ? limitId(c.id + ".dup" + std::to_string(i)) : d.id;
            Row& r = db.table("DuplicateFile").add({{"FileKey", id}, {"Component_", c.id}, {"File_", d.file}}, d.where);
            auto& def = db.tables.at("DuplicateFile").def;
            // Always named, so the short name is unique in the destination folder.
            r[size_t(def.columnIndex("DestName"))] = scopes[dir].makeFilename(name, d.shortName);
            if (!d.directory.empty()) r[size_t(def.columnIndex("DestFolder"))] = dir;
        }
    }

    /// A folder given to MoveFile: a directory of the package, a search result or a defined property.
    bool knownFolderProperty(const std::string& name) const {
        if (userDirs.count(name) || findStdDir(name) || name == "TARGETDIR") return true;
        for (auto& s : pkg.searches)
            if (s.property == name) return true;
        for (auto& [k, v] : pkg.msi.properties)
            if (k == name) return true;
        return false;
    }

    // ---- MoveFile (reference: "MoveFile Table"): MoveFiles copies or moves files that are already
    //      on the machine when the component is installed. Nothing is undone on uninstall.
    void moveFiles(const ir::Component& c) {
        for (size_t i = 0; i < c.moveFiles.size(); ++i) {
            auto& m = c.moveFiles[i];
            bool bad = false;
            for (auto* folder : {&m.sourceFolder, &m.destFolder})
                if (!folder->empty() && !knownFolderProperty(*folder)) {
                    diags.error("KOMPOU1192", m.where, "'" + *folder + "' is neither a directory nor a property of this package",
                                "Use a directory id, a property set by `searches` (e.g. the folder of an older version), or a\n"
                                "property defined in `properties` (custom actions can change it later).");
                    bad = true;
                }
            bool wildcard = m.sourceName.find_first_of("*?") != std::string::npos;
            if (wildcard && !m.destName.empty()) {
                diags.error("KOMPOU1193", m.where + ".destName", "`destName` cannot be used with the wildcard '" + m.sourceName + "'",
                            "Files matched by a wildcard keep their names; remove destName.");
                bad = true;
            }
            if (!m.destName.empty() && !isValidLongName(m.destName)) {
                diags.error("KOMPOU1044", m.where + ".destName", "'" + m.destName + "' is not a valid file name", "Use a valid file name.");
                bad = true;
            }
            if (bad) continue;
            if (userDirs.count(m.sourceFolder) || findStdDir(m.sourceFolder)) referenceDir(m.sourceFolder);
            if (userDirs.count(m.destFolder) || findStdDir(m.destFolder)) referenceDir(m.destFolder);
            std::string id = m.id.empty() ? limitId(c.id + ".move" + std::to_string(i)) : m.id;
            Row& r = db.table("MoveFile").add({{"FileKey", id}, {"Component_", c.id}, {"SourceFolder", m.sourceFolder},
                                               {"DestFolder", m.destFolder}, {"Options", m.move ? 1 : 0}},
                                              m.where);
            auto& def = db.tables.at("MoveFile").def;
            if (!m.sourceName.empty()) r[size_t(def.columnIndex("SourceName"))] = m.sourceName;
            if (!m.destName.empty()) {
                ShortNameScope tmp;
                r[size_t(def.columnIndex("DestName"))] = tmp.makeFilename(m.destName);
            }
        }
    }

    // ---- TypeLib (reference: "TypeLib Table"): RegisterTypeLibraries registers the key path file.
    void typeLibs(const ir::Component& c, bool hasKeyFile, const std::string& feature) {
        std::set<std::string> seen;
        for (auto& t : c.typeLibs) {
            if (!hasKeyFile) {
                diags.error("KOMPOU1182", t.where, "component '" + c.id + "' registers a type library but its key path is not a file",
                            "The .tlb (or the .dll/.exe that contains the type library) must be the component's key path.");
                return;
            }
            if (t.libId.empty()) continue;
            if (!seen.insert(t.libId + "|" + std::to_string(t.language)).second) {
                diags.error("KOMPOU1183", t.where, "type library " + t.libId + " is registered twice for language " + std::to_string(t.language),
                            "Register each library once per language.");
                continue;
            }
            if (!t.helpDirectory.empty() && !isKnownDirectory(t.helpDirectory)) {
                diags.error("KOMPOU1184", t.where + ".helpDirectory", "directory '" + t.helpDirectory + "' does not exist",
                            "Use a directory id from `directories`, or remove helpDirectory.");
                continue;
            }
            // Version: minor version in the low 8 bits, major version in the 16 bits above.
            Row& r = db.table("TypeLib").add({{"LibID", t.libId}, {"Language", t.language}, {"Component_", c.id},
                                              {"Version", t.major * 256 + t.minor}, {"Feature_", feature}},
                                             t.where);
            auto& def = db.tables.at("TypeLib").def;
            if (!t.description.empty()) r[size_t(def.columnIndex("Description"))] = t.description;
            if (!t.helpDirectory.empty()) {
                referenceDir(t.helpDirectory);
                r[size_t(def.columnIndex("Directory_"))] = t.helpDirectory;
            }
        }
    }

    // ---- AppSearch / RegLocator / DrLocator / Signature (reference: "AppSearch Table",
    //      "RegLocator Table", "DrLocator Table", "Signature Table")
    void searches() {
        std::set<std::string> seen;
        for (auto& s : pkg.searches) {
            if (!isMsiIdentifier(s.property) || toUpperAscii(s.property) != s.property) {
                diags.error("KOMPOU1150", s.where, "search property '" + s.property + "' must be a public (ALL UPPERCASE) property",
                            "AppSearch only sets public properties, e.g. searches: { PREVIOUSDIR: { ... } }.");
                continue;
            }
            if (!seen.insert(s.property).second) continue;
            std::string sig = limitId("kompou.search." + s.property);
            if (s.kind == "registry") {
                if (s.key.empty() || s.key.front() == '\\' || s.key.back() == '\\') {
                    diags.error("KOMPOU1151", s.where + ".registry.key", "registry key '" + s.key + "' is invalid",
                                "Give the key without the root, e.g. \"Software\\\\Vendor\\\\App\".");
                    continue;
                }
                int root = s.root == "HKCR" ? 0 : s.root == "HKCU" ? 1 : s.root == "HKU" ? 3 : 2;
                int type = s.as == "directory" ? 0 : 2;  // msidbLocatorTypeDirectory / msidbLocatorTypeRawValue
                if (s.win64.value_or(pkg.product.platform != ir::Platform::X86)) type |= 16;  // msidbLocatorType64bit
                Row& r = db.table("RegLocator").add({{"Signature_", sig}, {"Root", root}, {"Key", s.key}, {"Type", type}}, s.where);
                if (s.name) r[size_t(db.tables.at("RegLocator").def.columnIndex("Name"))] = *s.name;
            } else {
                if (s.kind == "file") {
                    ShortNameScope tmp;
                    Row& r = db.table("Signature").add({{"Signature", sig}, {"FileName", tmp.makeFilename(s.fileName)}}, s.where);
                    auto& def = db.tables.at("Signature").def;
                    if (!s.minVersion.empty()) r[size_t(def.columnIndex("MinVersion"))] = s.minVersion;
                    if (!s.maxVersion.empty()) r[size_t(def.columnIndex("MaxVersion"))] = s.maxVersion;
                }
                db.table("DrLocator").add({{"Signature_", sig}, {"Path", s.path}, {"Depth", s.depth}}, s.where);
            }
            db.table("AppSearch").add({{"Property", s.property}, {"Signature_", sig}}, s.where);
            // Searched values must reach the elevated part of a per-machine install.
            if (std::find(secureProps.begin(), secureProps.end(), s.property) == secureProps.end())
                secureProps.push_back(s.property);
        }
    }

    /// ICE64: every directory this package creates under a per-user profile folder
    /// must be removed explicitly (RemoveFile row with a null FileName).
    void removeProfileFolders() {
        // The first component that installs into each folder, that puts a shortcut into it, and that is in or below it.
        std::map<std::string, const ir::Component*> installsInto, shortcutInto, below;
        for (auto& c : pkg.components) {
            installsInto.emplace(c.directory, &c);
            for (auto& s : c.shortcuts) shortcutInto.emplace(s.directory, &c);
            // Up to the first folder that has a component already: those above it have one too.
            for (std::string cur = c.directory; userDirs.count(cur) && below.emplace(cur, &c).second;) cur = userDirs[cur]->parent;
        }
        for (auto& d : pkg.directories) {
            if (!inProfile(d.id) || removedFolders.count(d.id) || d.name == ".") continue;
            // Attach to the first component that installs into, or puts a shortcut into, this folder.
            const ir::Component* owner = nullptr;
            for (auto* owners : {&installsInto, &shortcutInto, &below})  // below: also accept a component in a sub-directory
                if (auto it = owners->find(d.id); !owner && it != owners->end()) owner = it->second;
            if (!owner) continue;  // nothing is installed there, so the folder is never created
            db.table("RemoveFile").add({{"FileKey", limitId("rmdir." + d.id)}, {"Component_", owner->id},
                                        {"DirProperty", d.id}, {"InstallMode", 2}},
                                       d.where);
            needs.removeFiles = true;
        }
    }

    // ---------------------------------------------------------------- icons / binaries
    void iconsAndBinaries() {
        for (auto& [id, path] : pkg.msi.icons) {
            std::error_code ec;
            if (!fs::is_regular_file(fs::u8path(path), ec)) {
                diags.error("KOMPOU1080", "icons." + id, "icon file not found: " + path, "Fix the path (relative to installer.ts).");
                continue;
            }
            auto ext = toLowerAscii(fs::u8path(id).extension().u8string());
            if (ext != ".ico" && ext != ".exe" && ext != ".dll")
                diags.warning("KOMPOU1081", "icons." + id, "icon id '" + id + "' has no .ico/.exe/.dll extension",
                              "Shortcuts and ARP need the Icon key to end in the file's extension, e.g. \"app.ico\".");
            iconIds.insert(id);
            db.table("Icon").add({{"Name", id}, {"Data", StreamSource{path}}}, "icons." + id);
        }
        if (!pkg.arp.icon.empty() && !iconIds.count(pkg.arp.icon))
            diags.error("KOMPOU1082", "arp.icon", "icon '" + pkg.arp.icon + "' is not defined",
                        "Add it under `icons`, e.g. icons: { \"app.ico\": \"assets/app.ico\" }.");
        for (auto& c : pkg.components)
            for (auto& s : c.shortcuts)
                if (!s.icon.empty() && !iconIds.count(s.icon))
                    diags.error("KOMPOU1083", s.where + ".icon", "icon '" + s.icon + "' is not defined",
                                "Add it under `icons`.");
        for (auto& [id, path] : pkg.msi.binaries) {
            std::error_code ec;
            if (!fs::is_regular_file(fs::u8path(path), ec)) {
                diags.error("KOMPOU1084", "binaries." + id, "binary file not found: " + path, "Fix the path.");
                continue;
            }
            db.table("Binary").add({{"Name", id}, {"Data", StreamSource{path}}}, "binaries." + id);
        }
    }

    // ---------------------------------------------------------------- upgrade
    void majorUpgrade() {
        auto& mu = pkg.majorUpgrade;
        if (!mu.enabled) return;
        needs.upgrade = true;
        needs.removeExistingProductsSchedule = mu.schedule;
        const std::set<std::string> schedules = {"afterInstallValidate", "afterInstallInitialize", "afterInstallExecute",
                                                 "afterInstallFinalize"};
        if (!schedules.count(mu.schedule))
            diags.error("KOMPOU1090", "majorUpgrade.schedule", "unknown schedule '" + mu.schedule + "'",
                        "Use afterInstallValidate (default), afterInstallInitialize, afterInstallExecute or afterInstallFinalize.");
        auto& t = db.table("Upgrade");
        const std::string& code = pkg.product.upgradeCode;
        // Upgrade.Attributes (reference: "Upgrade Table").
        const int MigrateFeatureStates = 1, OnlyDetect = 2, VersionMinInclusive = 256, VersionMaxInclusive = 512;
        int attrs = mu.migrateFeatures ? MigrateFeatureStates : 0;
        if (mu.allowDowngrades) {
            t.add({{"UpgradeCode", code}, {"VersionMin", std::string("0.0.0")},
                   {"Attributes", attrs | VersionMinInclusive}, {"ActionProperty", std::string("KOMPOU_UPGRADE_DETECTED")}},
                  "majorUpgrade");
        } else {
            t.add({{"UpgradeCode", code}, {"VersionMax", pkg.product.version},
                   {"Attributes", attrs | (mu.allowSameVersionUpgrades ? VersionMaxInclusive : 0)},
                   {"ActionProperty", std::string("KOMPOU_UPGRADE_DETECTED")}},
                  "majorUpgrade");
            t.add({{"UpgradeCode", code}, {"VersionMin", pkg.product.version}, {"Attributes", OnlyDetect},
                   {"ActionProperty", std::string("KOMPOU_DOWNGRADE_DETECTED")}},
                  "majorUpgrade");
            if (std::find(secureProps.begin(), secureProps.end(), "KOMPOU_DOWNGRADE_DETECTED") == secureProps.end())
                secureProps.push_back("KOMPOU_DOWNGRADE_DETECTED");
            if (!mu.downgradeErrorMessage.empty())
                db.table("LaunchCondition").add({{"Condition", std::string("Installed OR NOT KOMPOU_DOWNGRADE_DETECTED")},
                                                 {"Description", mu.downgradeErrorMessage}},
                                                "majorUpgrade.downgradeErrorMessage");
        }
        // First, unless `secureProperties` lists it (`kompou import` keeps the order of a package).
        if (std::find(secureProps.begin(), secureProps.end(), "KOMPOU_UPGRADE_DETECTED") == secureProps.end())
            secureProps.insert(secureProps.begin(), "KOMPOU_UPGRADE_DETECTED");
    }

    void launchConditions() {
        for (auto& lc : pkg.launchConditions) {
            if (lc.condition.empty() || lc.message.empty()) {
                diags.error("KOMPOU1091", lc.where, "launch condition needs both `condition` and `message`",
                            "The condition must be TRUE to continue; the message is shown when it is FALSE.");
                continue;
            }
            db.table("LaunchCondition").add({{"Condition", lc.condition}, {"Description", lc.message}}, lc.where);
        }
        if (db.has("LaunchCondition")) needs.launchConditions = true;
    }

    // ---------------------------------------------------------------- dialogs (src/msi/Ui.cpp)
    void dialogs() {
        if (pkg.ui.dialogs.empty()) return;
        UiContext ctx{pkg,
                      db,
                      diags,
                      opt.workDir,
                      [this](const std::string& k, const std::string& v) { setProp(k, v); },
                      [this](const std::string& k) {
                          for (auto& [n, v] : props)
                              if (n == k) return v;
                          return std::string();
                      },
                      secureProps,
                      hiddenProps,
                      generatedSequenceEntries,
                      [this](const std::string& key) {
                          auto it = filesByKey.find(key);
                          return it == filesByKey.end() ? std::string() : it->second.longName;
                      }};
        addUi(ctx);
    }

    // ---------------------------------------------------------------- custom actions
    bool caHostAdded = false;

    /// Adds the CA host DLL to the Binary table (once). `what` names the declarations that need it.
    bool addCaHost(const std::string& where, const std::string& what) {
        if (caHostAdded) return true;
        std::error_code ec;
        if (opt.caHostDll.empty() || !fs::is_regular_file(fs::u8path(opt.caHostDll), ec)) {
            std::string arch = pkg.product.platform == ir::Platform::X86     ? "x86"
                               : pkg.product.platform == ir::Platform::Arm64 ? "arm64"
                                                                             : "x64";
            diags.error("KOMPOU1300", where,
                        "the " + arch + " custom action host DLL is not available" +
                            (opt.caHostDll.empty() ? std::string(" (not embedded in this kompou.exe)") : ": " + opt.caHostDll),
                        what + " in a " + arch + " package need kompou-cahost-" + arch + ".dll.\n"
                        "Pass --cahost <path>, or build kompou with the host embedded: build the `" + arch + "` preset\n"
                        "and configure kompou's tree with -DKOMPOU_CAHOST_" + toUpperAscii(arch) + "=<path to kompou-cahost-" + arch + ".dll>\n"
                        "(the x64-all-hosts, x86-all-hosts and arm64-all-hosts presets embed all three; docs/build.md).");
            return false;
        }
        db.table("Binary").add({{"Name", std::string("KompouCaHost")}, {"Data", StreamSource{opt.caHostDll}}});
        caHostAdded = true;
        return true;
    }

    void customActions() {
        if (pkg.customActions.empty()) return;
        if (!addCaHost("customActions", "Script custom actions")) return;

        // Custom table read by the CA host: which script (Binary row) belongs to which action,
        // plus the formatted CustomActionData template for deferred actions.
        TableDef def{"KompouScript", {}};
        {
            ColumnDef a{"Action", ColumnKind::String, 72, false, true, false, "", "", "", "", "Identifier", ""};
            ColumnDef b{"Binary_", ColumnKind::String, 72, false, false, false, "", "", "Binary", "1", "Identifier", ""};
            ColumnDef d{"Data", ColumnKind::String, 0, true, false, false, "", "", "", "", "Formatted", ""};
            def.columns = {a, b, d};
        }
        auto& tScript = db.customTable(def);
        auto& tCA = db.table("CustomAction");

        std::set<std::string> ids;
        for (auto& ca : pkg.customActions) {
            const std::string& w = ca.where;
            if (!isMsiIdentifier(ca.id) || ca.id.size() > 60) {
                diags.error("KOMPOU1301", w, "custom action id '" + ca.id + "' is invalid",
                            "Use an identifier of at most 60 characters (Kompou appends suffixes for helper actions).");
                continue;
            }
            if (!ids.insert(ca.id).second) {
                diags.error("KOMPOU1302", w, "custom action '" + ca.id + "' is defined twice", "Rename one of them.");
                continue;
            }
            bool deferred = ca.execute != "immediate";
            if (ca.execute != "immediate" && ca.execute != "deferred" && ca.execute != "rollback" && ca.execute != "commit") {
                diags.error("KOMPOU1303", w + ".execute", "unknown execute '" + ca.execute + "'",
                            "Use immediate, deferred, rollback or commit.");
                continue;
            }
            if (!deferred && !ca.impersonate)
                diags.error("KOMPOU1304", w + ".impersonate", "immediate custom actions always impersonate the user",
                            "Remove `impersonate: false`, or make the action deferred (execute: \"deferred\").");
            if (!deferred && !ca.data.empty())
                diags.warning("KOMPOU1305", w + ".data", "`data` is only used by deferred custom actions",
                              "Immediate actions can read properties directly with session.property(name).");
            if (!deferred && ca.hideData)
                diags.warning("KOMPOU1310", w + ".hideData", "`hideData` is only used by deferred custom actions",
                              "Immediate actions have no CustomActionData; list secret properties in `hiddenProperties`.");
            if (ca.sequences.empty())
                diags.warning("KOMPOU1306", w, "custom action '" + ca.id + "' is never scheduled",
                              "Add `sequence: { after: \"InstallFiles\" }` (deferred) or `sequence: { after: \"CostFinalize\" }` (immediate).");

            // Script file in the Binary table.
            auto scriptPath = (fs::u8path(opt.workDir) / ("ca-" + ca.id + ".js")).u8string();
            {
                std::ofstream f(fs::u8path(scriptPath), std::ios::binary);
                f << ca.bundledCode;
            }
            std::string binKey = limitId("KompouJs." + ca.id);
            db.table("Binary").add({{"Name", binKey}, {"Data", StreamSource{scriptPath}}}, w);
            Row& sr = tScript.add({{"Action", ca.id}, {"Binary_", binKey}}, w);
            if (!ca.data.empty()) sr[2] = ca.data;

            // CustomAction.Type bits (reference: "Custom Action Types", "Custom Action In-Script Execution Options",
            // "Custom Action Return Processing Options").
            const int Dll = 1, TextDataProperty = 51, Continue = 64, InScript = 1024, Rollback = 256, Commit = 512,
                      NoImpersonate = 2048, HideTarget = 8192;
            int type = Dll;
            bool hide = false;
            if (ca.ignoreResult) type |= Continue;
            if (deferred) {
                type |= InScript;
                if (ca.execute == "rollback") type |= Rollback;
                if (ca.execute == "commit") type |= Commit;
                if (!ca.impersonate) type |= NoImpersonate;
                // Keep the formatted data out of the log when asked to, or when it contains a hidden
                // property: HideTarget hides the CustomActionData of the action itself and the value
                // X_Schedule sets, and listing the action in MsiHiddenProperties hides that property
                // (reference: "Custom Action Hidden Target Option", "MsiHiddenProperties property").
                hide = ca.hideData;
                for (auto& h : secretProps)
                    if (ca.data.find("[" + h + "]") != std::string::npos) hide = true;
                if (hide) {
                    type |= HideTarget;
                    if (std::find(hiddenProps.begin(), hiddenProps.end(), ca.id) == hiddenProps.end()) hiddenProps.push_back(ca.id);
                }
            }
            std::string selectId = ca.id + "_Select";
            std::string scheduleId = ca.id + "_Schedule";
            if (deferred) {
                // Type 51: Windows Installer itself sets the property named after the deferred action
                // (its CustomActionData) to "<id>|~|<formatted data>". No code of the user's session
                // takes part, so the user cannot choose what reaches the action, which may run as
                // LocalSystem; the host takes the code of <id> from its KOMPOU_DEFERRED_SCRIPTS resource.
                tCA.add({{"Action", scheduleId}, {"Type", TextDataProperty | (hide ? HideTarget : 0)}, {"Source", ca.id},
                         {"Target", ca.id + "|~|" + ca.data}},
                        w);
            } else {
                // Type 51: tell the host which action runs next (an immediate DLL action cannot
                // otherwise learn its own name); it reads that action's script from the Binary table.
                tCA.add({{"Action", selectId}, {"Type", TextDataProperty}, {"Source", std::string("KompouCurrentAction")},
                         {"Target", ca.id}},
                        w);
            }
            tCA.add({{"Action", ca.id}, {"Type", type}, {"Source", std::string("KompouCaHost")},
                     {"Target", std::string("RunScript")}},
                    w);

            for (auto& s : ca.sequences) {
                if (deferred && s.table != "InstallExecuteSequence") {
                    diags.error("KOMPOU1307", w + ".sequence", "deferred custom actions can only run in InstallExecuteSequence",
                                "Remove `table` or set it to \"InstallExecuteSequence\".");
                    continue;
                }
                // Chain: Select (immediate) or Schedule (deferred), then the action, all with the same condition.
                std::vector<std::string> chain = {deferred ? scheduleId : selectId, ca.id};
                if (s.sequence) {
                    for (size_t i = 0; i < chain.size(); ++i) {
                        ir::SequenceEntry e{chain[i], s, w};
                        e.ref.sequence = *s.sequence - int(chain.size() - 1 - i);
                        e.ref.after.clear();
                        e.ref.before.clear();
                        generatedSequenceEntries.push_back(e);
                    }
                } else if (!s.after.empty()) {
                    std::string anchor = s.after;
                    for (auto& a : chain) {
                        ir::SequenceEntry e{a, s, w};
                        e.ref.after = anchor;
                        e.ref.before.clear();
                        generatedSequenceEntries.push_back(e);
                        anchor = a;
                    }
                } else if (!s.before.empty()) {
                    std::string anchor = s.before;
                    for (auto it = chain.rbegin(); it != chain.rend(); ++it) {
                        ir::SequenceEntry e{*it, s, w};
                        e.ref.before = anchor;
                        e.ref.after.clear();
                        generatedSequenceEntries.push_back(e);
                        anchor = *it;
                    }
                } else {
                    diags.error("KOMPOU1308", w + ".sequence", "sequence needs `after`, `before` or `sequence`",
                                "e.g. sequence: { after: \"InstallFiles\", condition: \"NOT REMOVE\" }");
                }
            }
        }
    }

    // ---------------------------------------------------------------- sequences
    void sequences() {
        needs.appSearch = db.has("AppSearch");
        needs.duplicateFiles = db.has("DuplicateFile");
        needs.iniFiles = db.has("IniFile");
        needs.services = db.has("ServiceInstall") || db.has("ServiceControl");
        needs.serviceConfig = db.has("MsiServiceConfig");
        needs.classInfo = db.has("Class");
        needs.extensionInfo = db.has("Extension");
        needs.progIdInfo = db.has("ProgId");
        needs.mimeInfo = db.has("MIME");
        needs.removeRegistry = db.has("RemoveRegistry");
        needs.fonts = db.has("Font");
        needs.moveFiles = db.has("MoveFile");
        needs.typeLibs = db.has("TypeLib");
        // Raw table rows may also need standard actions.
        for (auto& rt : pkg.msi.tables) {
            if (rt.name == "Registry") needs.registry = true;
            if (rt.name == "Shortcut") needs.shortcuts = true;
            if (rt.name == "Environment") needs.environment = true;
            if (rt.name == "RemoveFile") needs.removeFiles = true;
            if (rt.name == "AppSearch") needs.appSearch = true;
            if (rt.name == "DuplicateFile") needs.duplicateFiles = true;
            if (rt.name == "IniFile") needs.iniFiles = true;
            if (rt.name == "ServiceInstall" || rt.name == "ServiceControl") needs.services = true;
            if (rt.name == "RemoveRegistry") needs.removeRegistry = true;
            if (rt.name == "LaunchCondition") needs.launchConditions = true;
            if (rt.name == "MsiServiceConfig") needs.serviceConfig = needs.services = true;
            if (rt.name == "Class") needs.classInfo = true;
            if (rt.name == "Extension") needs.extensionInfo = true;
            if (rt.name == "ProgId") needs.progIdInfo = true;
            if (rt.name == "MIME") needs.mimeInfo = true;
            if (rt.name == "Font") needs.fonts = true;
            if (rt.name == "MoveFile") needs.moveFiles = true;
            if (rt.name == "TypeLib") needs.typeLibs = true;
        }
        // AppSearch reads the Signature table for every row, also for registry searches; without
        // the table it stops with error 2228 (Unknown table 'Signature'), so the installation
        // fails before the launch conditions. An empty table is enough.
        if (needs.appSearch) db.table("Signature");
        seqTables = standardSequences(needs);
        auto find = [&](const std::string& name) -> SequenceTable* {
            for (auto& t : seqTables)
                if (t.name() == name) return &t;
            return nullptr;
        };
        // Actions that could not be placed; entries chained to them are skipped silently
        // so that one bad anchor yields one diagnostic.
        std::set<std::string> unplaced;
        auto place = [&](const ir::SequenceEntry& e) {
            if (unplaced.count(e.ref.after) || unplaced.count(e.ref.before)) {
                unplaced.insert(e.action);
                return;
            }
            auto t = find(e.ref.table);
            if (!t) {
                diags.error("KOMPOU1405", e.where, "unknown sequence table '" + e.ref.table + "'",
                            "Use InstallExecuteSequence, InstallUISequence, AdminExecuteSequence, AdminUISequence or AdvtExecuteSequence.");
                return;
            }
            try {
                if (e.ref.sequence) t->addFixed(e.action, *e.ref.sequence, e.ref.condition);
                else if (!e.ref.after.empty()) t->addAfter(e.action, e.ref.after, e.ref.condition, e.where);
                else if (!e.ref.before.empty()) t->addBefore(e.action, e.ref.before, e.ref.condition, e.where);
                else
                    diags.error("KOMPOU1406", e.where, "sequence entry for '" + e.action + "' needs after, before or sequence",
                                "e.g. { action: \"MyAction\", after: \"CostFinalize\" }");
            } catch (const FatalError& err) {
                Diagnostic d = err.diag;
                if (d.where.empty()) d.where = e.where;
                diags.add(d);
                unplaced.insert(e.action);
            }
        };
        for (auto& e : generatedSequenceEntries) place(e);
        for (auto& e : pkg.msi.sequenceEntries) place(e);

        // Deferred actions must sit between InstallInitialize and InstallFinalize.
        if (auto ex = find("InstallExecuteSequence")) {
            int lo = ex->sequenceOf("InstallInitialize").value_or(0), hi = ex->sequenceOf("InstallFinalize").value_or(0);
            for (auto& ca : pkg.customActions) {
                if (ca.execute == "immediate") continue;
                auto s = ex->sequenceOf(ca.id);
                if (s && (*s <= lo || *s >= hi))
                    diags.error("KOMPOU1309", ca.where,
                                "deferred action '" + ca.id + "' is scheduled at " + std::to_string(*s) +
                                    ", outside InstallInitialize (" + std::to_string(lo) + ") .. InstallFinalize (" +
                                    std::to_string(hi) + ")",
                                "Schedule it e.g. after: \"InstallFiles\" or before: \"InstallFinalize\".");
            }
        }

        for (auto& t : seqTables) {
            auto& tbl = db.table(t.name());
            for (auto& item : t.items()) {
                Row& r = tbl.add({{"Action", item.action}, {"Sequence", item.sequence}});
                if (!item.condition.empty()) r[1] = item.condition;
            }
        }
    }

    // ---------------------------------------------------------------- native actions
    // Firewall rules, configuration file edits and scheduled tasks of a component, and programs
    // to close: carried out by the native code of the CA host (cahost/Native.cpp), which takes
    // their settings from the copy of the host embedded in this package (KOMPOU_NATIVE).
    //
    // Per entry and direction (install when the component is installed, remove when it is
    // removed) there are a deferred action and its rollback action. Each gets its
    // CustomActionData from a Type 51 action right in front of it: Windows Installer itself
    // resolves the [references] of the settings, so no code of the user's (immediate actions)
    // runs in between and can change what the elevated actions do.
    void nativeActions() {
        if (pkg.native.empty()) return;
        if (!addCaHost(pkg.native.front().where, "Firewall rules, configuration edits, scheduled tasks and closeApplications")) return;

        auto& tCA = db.table("CustomAction");
        const int Dll = 1, SetProperty = 51, Continue = 64, InScript = 1024, Rollback = 256, Commit = 512, NoImpersonate = 2048,
                  HideTarget = 8192;
        const std::string sep = "|~|";
        // Per-user packages run the actions as the installing user (ICE105); the others as
        // LocalSystem, which can write to per-machine locations.
        const int elevated = pkg.product.scope == ir::InstallScope::PerUser ? 0 : NoImpersonate;
        const bool lateUpgrade = pkg.majorUpgrade.enabled && (pkg.majorUpgrade.schedule == "afterInstallExecute" ||
                                                               pkg.majorUpgrade.schedule == "afterInstallFinalize");
        // Per-machine installations only: firewall rules, and tasks that run as a service account
        // or for all users. ALLUSERS=2 without MSIINSTALLPERUSER is a per-machine installation.
        const std::string perMachine = "(ALLUSERS=1 OR (ALLUSERS=2 AND NOT MSIINSTALLPERUSER))";
        std::set<std::string> ids, componentIds;
        for (auto& c : pkg.components) componentIds.insert(c.id);

        // The deferred actions are placed in this order: removals after UnpublishFeatures (before
        // services stop and files go), installations before InstallServices (so that a service
        // starts with its edited configuration and firewall rule), or before RegisterUser.
        std::string removeAnchor = "UnpublishFeatures";
        bool services = false;
        for (auto& c : pkg.components) services = services || !c.services.empty();
        for (auto& t : pkg.msi.tables) services = services || t.name == "ServiceInstall" || t.name == "ServiceControl";
        std::string installAnchor = services ? "InstallServices" : "RegisterUser";
        std::vector<std::string> removeChain, installChain;
        bool records = false;  // something is kept for a rollback until the commit
        int counter = 0;

        auto chain = [&](std::vector<std::string>& c, const std::string& action, const std::string& cond, const std::string& where) {
            ir::SequenceEntry e;
            e.action = action;
            e.ref.condition = cond;
            e.where = where;
            c.push_back(action);
            generatedSequenceEntries.push_back(e);  // the anchor is filled in below
        };

        for (auto& e : pkg.native) {
            const std::string& w = e.where;
            if (!isMsiIdentifier(e.id) || e.id.size() > 50) {
                diags.error("KOMPOU1600", w, "id '" + e.id + "' is invalid",
                            "Use an identifier (letters, digits, _ and .) of at most 50 characters: `id: \"AppRule\"`.");
                continue;
            }
            if (!ids.insert(e.id).second) {
                diags.error("KOMPOU1601", w, "id '" + e.id + "' is used twice", "Give one of them another `id`.");
                continue;
            }
            auto spec = choc::json::parse(e.spec);
            auto text = [&](const char* k) { return spec.hasObjectMember(k) ? std::string(spec[k].getString()) : std::string(); };
            bool hidden = false;
            for (auto& [k, v] : e.fields)
                for (auto& h : secretProps)
                    if (v.find("[" + h + "]") != std::string::npos) hidden = true;

            if (e.kind == "closeApplication") {
                if (text("target").empty())
                    diags.error("KOMPOU1630", w + ".target", "`target` is empty", "e.g. target: \"app.exe\" or \"[#app.exe]\"");
                continue;  // one immediate action for all of them (below)
            }
            if (!componentIds.count(e.component)) continue;
            std::string cond = "$" + e.component;
            std::string extra;
            bool hasRemove = true;
            if (e.kind == "firewall") {
                if (text("program").empty() && text("port").empty())
                    diags.error("KOMPOU1602", w, "a firewall rule needs `program` or `port`",
                                "e.g. program: \"[#app.exe]\" or port: 8080 (or both).");
                if (!text("port").empty() && text("protocol") == "any")
                    diags.error("KOMPOU1603", w + ".protocol", "a port needs protocol \"tcp\" or \"udp\"", "Remove `protocol` (tcp) or set it to \"udp\".");
                if (pkg.product.scope == ir::InstallScope::PerUser)
                    diags.error("KOMPOU1604", w, "firewall rules need a per-machine installation",
                                "Use product.scope \"perMachine\" or \"perUserOrMachine\" (rules are then added for per-machine installs only).");
                if (pkg.product.scope == ir::InstallScope::PerUserOrMachine) extra = perMachine;
            } else if (e.kind == "configEdit") {
                std::string format = text("format"), path = text("path");
                if (format == "json" && !path.empty() && path[0] != '/')
                    diags.error("KOMPOU1610", w + ".path", "a JSON pointer starts with '/': '" + path + "'", "e.g. path: \"/Logging/LogLevel/Default\"");
                if (format != "json" && path.empty()) diags.error("KOMPOU1610", w + ".path", "`path` is empty", "e.g. path: \"/configuration/appSettings\"");
                if (format == "json" && text("type") == "json" && text("value").find('[') == std::string::npos) {
                    try {
                        (void)choc::json::parseValue(text("value"));
                    } catch (...) {
                        diags.error("KOMPOU1611", w + ".value", "the value is not JSON: " + text("value"),
                                    "Use type \"string\" for text, or give valid JSON, e.g. value: \"{\\\"a\\\": 1}\".");
                    }
                }
                hasRemove = text("onUninstall") != "keep";
            } else if (e.kind == "scheduledTask") {
                std::string runAs = text("runAs");
                bool privileged = runAs != "installingUser";
                if (pkg.product.scope == ir::InstallScope::PerUser && privileged)
                    diags.error("KOMPOU1620", w + ".runAs", "runAs \"" + runAs + "\" needs a per-machine installation",
                                "Per-user packages can only register tasks for the installing user: runAs: \"installingUser\".");
                if (pkg.product.scope == ir::InstallScope::PerUserOrMachine && privileged) extra = perMachine;
                auto triggers = spec["triggers"];
                if (triggers.size() == 0)
                    diags.error("KOMPOU1621", w + ".triggers", "a task needs at least one trigger", "e.g. triggers: [{ daily: { at: \"03:00\" } }]");
                auto iso = [](const std::string& d) {
                    return d.empty() || (d.size() >= 3 && d[0] == 'P' && d.find_first_not_of("PTYMWDHS0123456789.") == std::string::npos);
                };
                for (uint32_t i = 0; i < triggers.size(); ++i) {
                    auto t = triggers[i];
                    std::string tw = w + ".triggers[" + std::to_string(i) + "]";
                    std::string type(t["type"].getString());
                    if (type == "daily" || type == "weekly") {
                        std::string at(t["at"].getString());
                        bool ok = at.size() == 5 && at[2] == ':' && isdigit((unsigned char)at[0]) && isdigit((unsigned char)at[1]) &&
                                  isdigit((unsigned char)at[3]) && isdigit((unsigned char)at[4]) && std::stoi(at.substr(0, 2)) < 24 &&
                                  std::stoi(at.substr(3)) < 60;
                        if (!ok) diags.error("KOMPOU1622", tw + ".at", "'" + at + "' is not a time", "Use \"HH:MM\" (24 hours), e.g. \"03:00\".");
                        if (!iso(std::string(t["repeat"].getString())))
                            diags.error("KOMPOU1623", tw + ".repeat", "'" + std::string(t["repeat"].getString()) + "' is not an ISO 8601 duration",
                                        "e.g. \"PT1H\" (every hour) or \"PT15M\".");
                    }
                    if (type == "daily" && (t["every"].getInt64() < 1 || t["every"].getInt64() > 365))
                        diags.error("KOMPOU1624", tw + ".every", "`every` must be 1 to 365 (days)", "e.g. every: 2");
                    if (type == "weekly") {
                        static const std::set<std::string> days = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
                        auto d = t["days"];
                        if (d.size() == 0) diags.error("KOMPOU1624", tw + ".days", "`days` is empty", "e.g. days: [\"monday\", \"thursday\"]");
                        for (uint32_t k = 0; k < d.size(); ++k)
                            if (!days.count(std::string(d[k].getString())))
                                diags.error("KOMPOU1624", tw + ".days", "'" + std::string(d[k].getString()) + "' is not a day",
                                            "Use monday, tuesday, wednesday, thursday, friday, saturday or sunday.");
                    }
                    if ((type == "logon" || type == "boot") && !iso(std::string(t["delay"].getString())))
                        diags.error("KOMPOU1623", tw + ".delay", "'" + std::string(t["delay"].getString()) + "' is not an ISO 8601 duration",
                                    "e.g. \"PT30S\" or \"PT5M\".");
                    if (type == "boot" && !privileged)
                        diags.error("KOMPOU1625", tw, "a boot trigger needs a task that runs as a service account",
                                    "Use runAs \"system\" (or localService / networkService), or a logon trigger.");
                }
                if (!iso(text("timeLimit")))
                    diags.error("KOMPOU1623", w + ".timeLimit", "'" + text("timeLimit") + "' is not an ISO 8601 duration", "e.g. \"PT1H\"");
            }

            // CustomActionData: id, direction, rollback disabled, then each setting that has a
            // [reference] (resolved by Windows Installer; the others are taken from the settings).
            auto cad = [&](const char* op) {
                std::string t = e.id + sep + op + sep + "[RollbackDisabled]" + sep + "[UpgradeCode]";
                for (auto& [k, v] : e.fields) t += sep + (v.find('[') != std::string::npos ? v : std::string());
                return t;
            };
            std::string base = e.id.size() <= 60 ? "Kompou_" + e.id : "KompouNative" + std::to_string(++counter);
            auto add = [&](std::vector<std::string>& c, const std::string& action, int type, const char* op, const std::string& condition) {
                tCA.add({{"Action", action + "_D"}, {"Type", SetProperty}, {"Source", action}, {"Target", cad(op)}}, w);
                chain(c, action + "_D", condition, w);
                tCA.add({{"Action", action}, {"Type", type | (hidden ? HideTarget : 0)}, {"Source", std::string("KompouCaHost")},
                         {"Target", std::string("RunNative")}},
                        w);
                chain(c, action, condition, w);
                if (hidden && std::find(hiddenProps.begin(), hiddenProps.end(), action) == hiddenProps.end()) hiddenProps.push_back(action);
            };
            auto both = [](const std::string& a, const std::string& b) { return b.empty() ? a : "(" + a + ") AND " + b; };
            std::string removeCond = both(cond + "=2", extra);
            if (lateUpgrade) removeCond = both(removeCond, "NOT UPGRADINGPRODUCTCODE");
            if (hasRemove) {
                add(removeChain, base + "_RR", Dll | InScript | elevated | Rollback, "remove", removeCond);
                add(removeChain, base + "_R", Dll | InScript | elevated, "remove", removeCond);
            }
            std::string installCond = both(cond + ">2", extra);
            records = true;
            add(installChain, base + "_IR", Dll | InScript | elevated | Rollback, "install", installCond);
            add(installChain, base + "_I", Dll | InScript | elevated, "install", installCond);
        }

        // Commit: what the actions kept for a rollback (the backups of the edited files, the replaced firewall rules and
        // tasks) is deleted when the installation succeeds.
        if (records) {
            std::string t = std::string("commit") + sep + "commit" + sep + "[RollbackDisabled]" + sep + "[UpgradeCode]";
            tCA.add({{"Action", std::string("KompouNativeCommit_D")}, {"Type", SetProperty}, {"Source", std::string("KompouNativeCommit")},
                     {"Target", t}});
            tCA.add({{"Action", std::string("KompouNativeCommit")}, {"Type", Dll | InScript | elevated | Commit},
                     {"Source", std::string("KompouCaHost")}, {"Target", std::string("RunNative")}});
            chain(installChain, "KompouNativeCommit_D", "", "native actions");
            chain(installChain, "KompouNativeCommit", "", "native actions");
        }

        // Anchor the chains. After an anchor: each action after the one before it. Before an
        // anchor: each action before the anchor, placed from the last one back (an action placed
        // later before the same anchor goes in front of those placed earlier).
        auto anchorChain = [&](const std::vector<std::string>& c, const std::string& anchor, bool before) {
            if (c.empty()) return;
            std::vector<size_t> at;
            for (size_t i = 0; i < generatedSequenceEntries.size(); ++i) {
                auto& g = generatedSequenceEntries[i];
                auto it = std::find(c.begin(), c.end(), g.action);
                if (it == c.end()) continue;
                at.push_back(i);
                if (before) g.ref.before = anchor;
                else if (it == c.begin()) g.ref.after = anchor;
                else g.ref.after = *(it - 1);
            }
            if (before)
                for (size_t i = 0, j = at.size(); i + 1 < j; ++i, --j)
                    std::swap(generatedSequenceEntries[at[i]], generatedSequenceEntries[at[j - 1]]);
        };
        anchorChain(removeChain, removeAnchor, false);
        anchorChain(installChain, installAnchor, true);

        // Programs to close: one immediate action before InstallValidate, where Windows Installer
        // looks for files in use.
        bool close = false;
        for (auto& e : pkg.native) close = close || e.kind == "closeApplication";
        if (close) {
            tCA.add({{"Action", std::string("KompouCloseApplications")}, {"Type", Dll | Continue}, {"Source", std::string("KompouCaHost")},
                     {"Target", std::string("CloseApplications")}});
            ir::SequenceEntry e;
            e.action = "KompouCloseApplications";
            e.ref.before = "InstallValidate";
            e.where = "closeApplications";
            generatedSequenceEntries.push_back(e);
        }
    }

    // ---------------------------------------------------------------- raw tables
    void rawTables() {
        for (auto& rt : pkg.msi.tables) {
            Table* t = nullptr;
            auto stdDef = findStandardTable(rt.name);
            if (stdDef && !rt.columns.empty()) {
                diags.error("KOMPOU2010", rt.where, "'" + rt.name + "' is a standard table; do not declare its columns",
                            "Remove `columns` from table(\"" + rt.name + "\").");
                continue;
            }
            if (stdDef) {
                t = &db.table(rt.name);
            } else {
                if (rt.columns.empty()) {
                    diags.error("KOMPOU2011", rt.where, "'" + rt.name + "' is not a standard table",
                                "Check the spelling (table names are case-sensitive) or declare a custom table:\n"
                                "table(\"" + rt.name + "\", { columns: { Id: \"s72*\", Value: \"S255\" } })");
                    continue;
                }
                if (!isMsiIdentifier(rt.name) || rt.name.size() > 31) {
                    diags.error("KOMPOU2012", rt.where, "custom table name '" + rt.name + "' is invalid",
                                "Use an identifier of at most 31 characters.");
                    continue;
                }
                TableDef def{rt.name, {}};
                bool anyKey = false;
                for (auto& c : rt.columns) {
                    auto cd = parseIdtType(c.name, c.type);
                    if (!cd) {
                        diags.error("KOMPOU2013", rt.where + ".columns." + c.name, "bad column type '" + c.type + "'",
                                    "Use IDT notation: s72 (string), S255 (nullable string), L0 (localizable), i2/i4 (int),\n"
                                    "I2/I4 (nullable int), v0 (binary). Append '*' for primary key columns.");
                        continue;
                    }
                    cd->primaryKey = c.primaryKey;
                    cd->localizable = cd->localizable || c.localizable;
                    anyKey |= c.primaryKey;
                    def.columns.push_back(*cd);
                }
                if (!anyKey && !def.columns.empty()) def.columns[0].primaryKey = true;
                t = &db.customTable(def);
            }
            for (size_t ri = 0; ri < rt.rows.size(); ++ri) {
                std::string where = rt.where + ".rows[" + std::to_string(ri) + "]";
                Row row(t->def.columns.size());
                bool ok = true;
                for (auto& [col, cell] : rt.rows[ri]) {
                    int idx = t->def.columnIndex(col);
                    if (idx < 0) {
                        std::vector<std::string> names;
                        for (auto& c : t->def.columns) names.push_back(c.name);
                        diags.error("KOMPOU2014", where, "table " + rt.name + " has no column '" + col + "'",
                                    "Valid columns: " + join(names, ", "));
                        ok = false;
                        continue;
                    }
                    if (std::holds_alternative<long long>(cell)) {
                        auto v = std::get<long long>(cell);
                        if (v < INT_MIN || v > INT_MAX) {
                            diags.error("KOMPOU2015", where, "value " + std::to_string(v) + " does not fit in 32 bits",
                                        "Use a smaller number.");
                            ok = false;
                            continue;
                        }
                        row[size_t(idx)] = int(v);
                    } else if (auto s = std::get_if<std::string>(&cell)) {
                        row[size_t(idx)] = *s;
                    } else if (auto f = std::get_if<ir::RawFileRef>(&cell)) {
                        std::error_code ec;
                        if (!fs::is_regular_file(fs::u8path(f->path), ec)) {
                            diags.error("KOMPOU2016", where, "file not found: " + f->path, "Fix the path (relative to installer.ts).");
                            ok = false;
                            continue;
                        }
                        row[size_t(idx)] = StreamSource{f->path};
                    }
                }
                if (ok) t->addRow(std::move(row), where);
            }
        }
    }

    // ---------------------------------------------------------------- media + summary
    void media() {
        auto& m = pkg.media;
        if (m.compression != "none" && m.compression != "mszip" && m.compression != "lzx")
            diags.error("KOMPOU1500", "media.compression", "unknown compression '" + m.compression + "'",
                        "Use \"mszip\" (default), \"lzx\" (smaller, slower) or \"none\".");
        if (!isValidShortName(m.cabinet))
            diags.error("KOMPOU1501", "media.cabinet", "cabinet name '" + m.cabinet + "' is not an 8.3 name",
                        "Use a short name such as \"product.cab\".");
        if (m.maxCabinetSize != 0 && (m.maxCabinetSize < 1 || m.maxCabinetSize > 2047))
            diags.error("KOMPOU1502", "media.maxCabinetSize", "maxCabinetSize must be 1 to 2047 (MB), got " + std::to_string(m.maxCabinetSize),
                        "A cabinet holds at most 2 GB; the default is 16 (embedded) or 512 (external).");
        if (m.maxCabinetFiles < 1 || m.maxCabinetFiles > 65535)
            diags.error("KOMPOU1503", "media.maxCabinetFiles", "maxCabinetFiles must be 1 to 65535, got " + std::to_string(m.maxCabinetFiles),
                        "A cabinet holds at most 65535 files (the default).");
        for (auto& k : m.unusedKeys)
            diags.warning("KOMPOU1504", "media." + k, "'" + k + "' has no effect with layout: \"uncompressed\"",
                          "An uncompressed layout has no cabinets; remove the key or use layout \"embedded\" or \"external\".");
        if (diags.hasErrors()) return;

        // Media table (reference: "Media Table"): one row per cabinet; LastSequence is the
        // File.Sequence of its last file. Files are stored under their File key.
        if (m.layout == "uncompressed") {
            db.table("Media").add({{"DiskId", 1}, {"LastSequence", fileSequence}});
            uncompressedLayout();
            return;
        }
        out.embedCabinets = m.layout == "embedded";
        // Defaults: embedded cabinets are invisible, so small ones that compress in parallel (MSZIP
        // in cabinet.dll manages about 2 MB/s per thread); external ones are files to ship, so fewer.
        int maxSize = m.maxCabinetSize != 0 ? m.maxCabinetSize : out.embedCabinets ? 16 : 512;
        auto counts = planCabinets(out.cabEntries, uint64_t(maxSize) * 1024 * 1024, size_t(m.maxCabinetFiles));
        if (counts.size() > 32767)
            diags.error("KOMPOU1505", "media", std::to_string(counts.size()) + " cabinets are more than the Media table holds (32767)",
                        "Raise maxCabinetSize or maxCabinetFiles.");
        if (counts.empty()) {
            db.table("Media").add({{"DiskId", 1}, {"LastSequence", 0}});
            return;
        }
        size_t next = 0;
        for (size_t i = 0; i < counts.size(); ++i) {
            CabinetPlan cab;
            cab.name = cabinetName(m.cabinet, i + 1, counts.size());
            cab.entries.assign(out.cabEntries.begin() + ptrdiff_t(next), out.cabEntries.begin() + ptrdiff_t(next + counts[i]));
            next += counts[i];
            // '#' = cabinet stored as a stream inside the package; without it, a file in the
            // package's folder.
            db.table("Media").add({{"DiskId", int(i + 1)},
                                   {"LastSequence", int(next)},
                                   {"Cabinet", (out.embedCabinets ? "#" : "") + cab.name}});
            out.cabinets.push_back(std::move(cab));
        }
    }

    // Source paths of an uncompressed layout (reference: "Using a Source Image", "Directory Table"):
    // the source part of each DefaultDir ("target:source"), long names, below the package's folder.
    void uncompressedLayout() {
        auto text = [](const Row& r, int i) { return i >= 0 && size_t(i) < r.size() ? cellToString(r[size_t(i)]) : std::string(); };
        auto longName = [](std::string s) {
            auto bar = s.find('|');
            return bar == std::string::npos ? s : s.substr(bar + 1);
        };
        std::map<std::string, std::pair<std::string, std::string>> dirs;  // id -> (parent, source name)
        {
            auto& t = db.table("Directory");
            int ci = t.def.columnIndex("Directory"), pi = t.def.columnIndex("Directory_Parent"), di = t.def.columnIndex("DefaultDir");
            for (auto& r : t.rows) {
                auto dd = text(r, di);
                auto colon = dd.find(':');
                dirs[text(r, ci)] = {text(r, pi), longName(colon == std::string::npos ? dd : dd.substr(colon + 1))};
            }
        }
        std::map<std::string, std::string> cache;
        std::function<std::string(const std::string&, int)> path = [&](const std::string& id, int depth) -> std::string {
            if (auto it = cache.find(id); it != cache.end()) return it->second;
            auto it = dirs.find(id);
            if (it == dirs.end() || depth > 256) return {};
            auto& [parent, name] = it->second;
            std::string p = parent.empty() || parent == id ? std::string() : path(parent, depth + 1);
            if (!parent.empty() && parent != id && name != "." && !name.empty()) p += name + "\\";
            return cache[id] = p;
        };
        std::map<std::string, std::string> compDir;
        {
            auto& t = db.table("Component");
            int ci = t.def.columnIndex("Component"), di = t.def.columnIndex("Directory_");
            for (auto& r : t.rows) compDir[text(r, ci)] = text(r, di);
        }
        std::map<std::string, std::pair<std::string, std::string>> files;  // key -> (component, long name)
        {
            auto& t = db.table("File");
            int ki = t.def.columnIndex("File"), ci = t.def.columnIndex("Component_"), ni = t.def.columnIndex("FileName");
            for (auto& r : t.rows) files[text(r, ki)] = {text(r, ci), longName(text(r, ni))};
        }
        for (auto& e : out.cabEntries) {
            auto& [component, name] = files[e.nameInCab];
            out.layoutFiles.push_back({e.sourcePath, path(compDir[component], 0) + name});
        }
    }

    void summary() {
        auto& s = db.summary;
        auto& p = pkg.product;
        db.codepage = p.codepage;
        s.codepage = p.codepage;
        s.subject = p.name;
        s.author = p.manufacturer;
        s.lastAuthor = p.manufacturer;
        s.comments = p.comments.empty() ? p.description : p.comments;
        if (!p.keywords.empty()) s.keywords = p.keywords;
        // Template: platform;language (reference: "Template Summary").
        const char* plat = p.platform == ir::Platform::X86 ? "Intel" : p.platform == ir::Platform::X64 ? "x64" : "Arm64";
        s.templ = std::string(plat) + ";" + std::to_string(p.language);
        // Page Count = minimum Windows Installer version (schema). 500 (Windows Installer 5.0,
        // Windows 7 and later) enables the full Shortcut table (ICE66) and MSIINSTALLPERUSER.
        s.pageCount = 500;
        // Word Count: 2 = compressed source; +8 = elevated privileges not required (per-user).
        // Bit 3 ("no elevation"): per-user and dual-purpose packages; a dual-purpose package
        // elevates only when the per-machine scope is chosen.
        // Bit 1 clear (uncompressed layout): the files are loose, with long names (bit 0 clear).
        s.wordCount = (pkg.media.layout == "uncompressed" ? 0 : 2) | (p.scope != ir::InstallScope::PerMachine ? 8 : 0);
        s.appName = std::string("Kompou ") + KOMPOU_VERSION;
        // Package code: unique per build (reference: "Package Codes").
        s.revisionNumber = formatGuid(uuidV4());
    }
};

} // namespace

bool isStandardDirectory(const std::string& id) { return id == "TARGETDIR" || findStdDir(id) != nullptr; }

bool standardDirectoryFlags(const std::string& id, bool& profile, bool& bits32) {
    auto sd = findStdDir(id);
    if (!sd) return false;
    profile = sd->profile;
    bits32 = sd->bits32;
    return true;
}

std::string limitIdentifier(const std::string& id) { return limitId(id); }

bool lower(const ir::Package& pkg, const LowerOptions& opt, LowerResult& out, Diagnostics& diags) {
    Lowerer l(pkg, opt, out, diags);
    return l.run();
}

} // namespace kompou::msi
