#include "msi/Inspect.h"

#include "core/Diagnostics.h"
#include "core/JsonWriter.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "msi/Preview.h"

#include <choc/text/choc_JSON.h>

#include <windows.h>
#include <knownfolders.h>
#include <shlobj.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <functional>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kompou::msi {

namespace fs = std::filesystem;

namespace {

using Props = std::map<std::string, std::string>;

// ----------------------------------------------------------------- table access

struct Row {
    const SnapshotTable* table = nullptr;
    const std::vector<SnapshotCell>* cells = nullptr;

    std::string operator[](const char* column) const {
        int c = table->column(column);
        return c < 0 ? std::string() : (*cells)[size_t(c)].text;
    }
    bool isNull(const char* column) const {
        int c = table->column(column);
        return c < 0 || (*cells)[size_t(c)].kind == SnapshotCell::Kind::Null;
    }
    long long num(const char* column, long long def = 0) const {
        int c = table->column(column);
        if (c < 0 || (*cells)[size_t(c)].kind != SnapshotCell::Kind::Integer) return def;
        return std::atoll((*cells)[size_t(c)].text.c_str());
    }
};

std::vector<Row> rowsOf(const Snapshot& s, const char* name) {
    std::vector<Row> out;
    if (auto t = s.table(name))
        for (auto& [key, cells] : t->rows) out.push_back({t, &cells});
    return out;
}

/// The long name of a "short|long" file or folder name.
std::string longName(const std::string& n) {
    auto bar = n.find('|');
    return bar == std::string::npos ? n : n.substr(bar + 1);
}

std::string fs_filename(const std::string& path) {
    auto slash = path.find_last_of('\\');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

std::string withSlash(std::string p) {
    if (!p.empty() && p.back() != '\\') p += '\\';
    return p;
}

std::string knownFolder(REFKNOWNFOLDERID id) {
    PWSTR p = nullptr;
    std::string r;
    if (SUCCEEDED(SHGetKnownFolderPath(id, KF_FLAG_DONT_VERIFY, nullptr, &p)) && p) r = narrow(p);
    CoTaskMemFree(p);
    return withSlash(r);
}

bool is64BitWindows() {
#if defined(_WIN64)
    return true;
#else
    // The x86 kompou.exe: IsWow64Process reports FALSE under x86 emulation on ARM64 Windows, so ask
    // IsWow64Process2 (Windows 10 1709 and later) first.
    using IsWow64Process2Fn = BOOL(WINAPI*)(HANDLE, USHORT*, USHORT*);
    if (auto fn = reinterpret_cast<IsWow64Process2Fn>(
            reinterpret_cast<void*>(GetProcAddress(GetModuleHandleW(L"kernel32.dll"), "IsWow64Process2")))) {
        USHORT processMachine = 0, nativeMachine = 0;
        if (fn(GetCurrentProcess(), &processMachine, &nativeMachine)) return processMachine != IMAGE_FILE_MACHINE_UNKNOWN;
    }
    BOOL wow = FALSE;
    return IsWow64Process(GetCurrentProcess(), &wow) && wow;
#endif
}

/// A folder of 64-bit Windows. FOLDERID_ProgramFilesX64 and FOLDERID_ProgramFilesCommonX64 are not
/// available to 32-bit processes (the x86 kompou.exe), and FOLDERID_System names SysWOW64 there, so a
/// 32-bit build reads them from the environment and the Windows folder instead.
std::string folder64(REFKNOWNFOLDERID id) {
#if defined(_WIN64)
    return knownFolder(id);
#else
    wchar_t buf[MAX_PATH];
    if (IsEqualGUID(id, FOLDERID_ProgramFilesX64) || IsEqualGUID(id, FOLDERID_ProgramFilesCommonX64)) {
        auto name = IsEqualGUID(id, FOLDERID_ProgramFilesX64) ? L"ProgramW6432" : L"CommonProgramW6432";
        DWORD n = GetEnvironmentVariableW(name, buf, MAX_PATH);
        return n > 0 && n < MAX_PATH ? withSlash(narrow(std::wstring_view(buf, n))) : std::string();
    }
    if (IsEqualGUID(id, FOLDERID_System)) {
        UINT n = GetSystemWindowsDirectoryW(buf, MAX_PATH);
        return n > 0 && n < MAX_PATH ? withSlash(narrow(std::wstring_view(buf, n))) + "system32\\" : std::string();
    }
    return knownFolder(id);
#endif
}

std::string summaryText(const Snapshot& s, const std::string& name) {
    for (auto& [k, v] : s.summary) {
        if (k != name) continue;
        try {
            auto value = choc::json::parseValue(v);
            if (value.isString()) return std::string(value.getString());
            if (value.isInt()) return std::to_string(value.getWithDefault<int64_t>(0));
        } catch (...) {
        }
        return v;
    }
    return {};
}

// ------------------------------------------------------------- standard actions

const std::map<std::string, std::string>& standardActionDescriptions() {
    static const std::map<std::string, std::string> m = {
        {"AppSearch", "Searches the system for existing files, folders and registry values (AppSearch table)"},
        {"LaunchConditions", "Stops the installation when a launch condition is false"},
        {"FindRelatedProducts", "Looks for installed products with the same UpgradeCode (Upgrade table)"},
        {"ValidateProductID", "Validates the product ID"},
        {"CostInitialize", "Starts costing: reads the Directory, Component and Feature tables"},
        {"FileCost", "Computes the disk space the files need"},
        {"CostFinalize", "Resolves the target folders and decides which components are installed"},
        {"MigrateFeatureStates", "Copies the feature selection of the product being upgraded"},
        {"InstallValidate", "Checks the disk space and the files in use"},
        {"InstallInitialize", "Starts the installation script (deferred actions run after this)"},
        {"ProcessComponents", "Registers the components with Windows Installer"},
        {"UnpublishFeatures", "Removes the feature registration"},
        {"UnpublishProduct", "Removes the product registration"},
        {"StopServices", "Stops services (ServiceControl table)"},
        {"DeleteServices", "Deletes services (ServiceControl table)"},
        {"UnregisterComPlus", "Unregisters COM+ applications"},
        {"SelfUnregModules", "Unregisters self-registering modules"},
        {"UnregisterTypeLibraries", "Unregisters type libraries"},
        {"RemoveODBC", "Removes ODBC drivers and data sources"},
        {"UnregisterFonts", "Unregisters fonts"},
        {"RemoveRegistryValues", "Deletes registry values (Registry and RemoveRegistry tables)"},
        {"UnregisterClassInfo", "Removes COM class registrations"},
        {"UnregisterExtensionInfo", "Removes file extension registrations"},
        {"UnregisterProgIdInfo", "Removes ProgId registrations"},
        {"UnregisterMIMEInfo", "Removes MIME type registrations"},
        {"RemoveIniValues", "Removes INI file entries"},
        {"RemoveShortcuts", "Deletes shortcuts"},
        {"RemoveEnvironmentStrings", "Removes environment variables"},
        {"RemoveDuplicateFiles", "Deletes duplicated files"},
        {"RemoveFiles", "Deletes files (File and RemoveFile tables) and empty folders"},
        {"RemoveFolders", "Deletes empty folders"},
        {"CreateFolders", "Creates folders (CreateFolder table)"},
        {"MoveFiles", "Moves or copies existing files (MoveFile table)"},
        {"InstallFiles", "Copies the files of the package to the target folders"},
        {"PatchFiles", "Applies file patches"},
        {"DuplicateFiles", "Copies installed files (DuplicateFile table)"},
        {"BindImage", "Binds executables to imported DLLs"},
        {"CreateShortcuts", "Creates shortcuts (Shortcut table)"},
        {"RegisterClassInfo", "Registers COM classes (Class table)"},
        {"RegisterExtensionInfo", "Registers file extensions (Extension table)"},
        {"RegisterProgIdInfo", "Registers ProgIds (ProgId table)"},
        {"RegisterMIMEInfo", "Registers MIME types (MIME table)"},
        {"WriteRegistryValues", "Writes registry values (Registry table)"},
        {"WriteIniValues", "Writes INI file entries (IniFile table)"},
        {"WriteEnvironmentStrings", "Sets environment variables (Environment table)"},
        {"RegisterFonts", "Registers fonts (Font table)"},
        {"InstallODBC", "Installs ODBC drivers and data sources"},
        {"RegisterTypeLibraries", "Registers type libraries (TypeLib table)"},
        {"SelfRegModules", "Calls DllRegisterServer on self-registering modules"},
        {"RegisterComPlus", "Registers COM+ applications"},
        {"InstallServices", "Registers services (ServiceInstall table)"},
        {"MsiConfigureServices", "Configures services (MsiServiceConfig tables)"},
        {"StartServices", "Starts services (ServiceControl table)"},
        {"RegisterUser", "Registers the user information"},
        {"RegisterProduct", "Registers the product and caches the package"},
        {"PublishComponents", "Publishes qualified components"},
        {"MsiPublishAssemblies", "Publishes assemblies"},
        {"MsiUnpublishAssemblies", "Unpublishes assemblies"},
        {"PublishFeatures", "Registers the installed features"},
        {"PublishProduct", "Registers the product (advertising information)"},
        {"InstallFinalize", "Runs the installation script; deferred actions run here"},
        {"RemoveExistingProducts", "Uninstalls the older products found by FindRelatedProducts (major upgrade)"},
        {"InstallExecute", "Runs the installation script so far"},
        {"InstallExecuteAgain", "Runs the installation script so far"},
        {"ExecuteAction", "Switches from the UI sequence to the execute sequence"},
        {"ScheduleReboot", "Asks for a restart at the end"},
        {"ForceReboot", "Restarts during the installation"},
        {"AllocateRegistrySpace", "Makes sure the registry has room"},
        {"SetODBCFolders", "Sets the folders of ODBC drivers"},
        {"IsolateComponents", "Isolates shared components"},
        {"MsiLockPermissionsEx", "Sets permissions (MsiLockPermissionsEx table)"},
        {"InstallAdminPackage", "Copies the package for an administrative installation"},
        {"CCPSearch", "Compliance check search"},
        {"RMCCPSearch", "Compliance check search"},
        {"ResolveSource", "Locates the installation source"},
        {"DisableRollback", "Turns off rollback"},
        {"SetODBCFolders", "Sets ODBC folders"},
    };
    return m;
}

// ----------------------------------------------------------------- the context

class Inspector {
public:
    Inspector(const Snapshot& s, const std::string& path, const InspectOptions& o, const std::map<std::string, std::string>& b)
        : snap(s), packagePath(path), opt(o), binaries(b) {}

    std::string run();

private:
    const Snapshot& snap;
    std::string packagePath;
    const InspectOptions& opt;
    const std::map<std::string, std::string>& binaries;
    JsonWriter w;

    bool win64 = is64BitWindows();
    std::string packageScope, effectiveScope;
    bool redirectedPerUser = false;  // dual-purpose package installed per-user
    Props props;                     // install-time property values
    std::set<std::string> explicitProps;
    std::map<std::string, std::string> standardFolders;

    struct Dir {
        std::string parent, defaultDir, path, origin;
    };
    std::map<std::string, Dir> dirs;
    std::map<std::string, std::string> componentDir;  // component -> directory id
    std::map<std::string, std::string> componentKeyPath;
    std::map<std::string, int> componentAttrs;
    std::set<std::string> stayingComponents;          // permanent, or without a GUID: not removed on uninstall
    std::set<std::string> removedValueKeys;           // actual keys (lower case, with a final "\\") of the values that go on uninstall
    std::map<std::string, std::string> createdKeys;   // Registry row with the name "+" -> its key, in the same form
    std::map<std::string, std::vector<std::string>> componentFeatures;
    std::map<std::string, std::string> filePath;
    std::set<std::string> customActions, dialogs, features;
    std::set<std::string> searchedProperties;

    bool perMachine() const { return effectiveScope == "machine"; }

    mutable size_t grown = 0;  // bytes that format() has added to the texts of the package

    std::string format(const std::string& s) const;
    std::string dirPath(const std::string& idOrProperty) const;
    void initMachineProperties();
    void initFolders();
    void resolveDirectories();
    void applyPropertyActions(bool beforeCostFinalize);

    void writePackage();
    void writeScope();
    void writeDirectories();
    void writeFeatures();
    void writeComponents();
    void writeFiles();
    void writeFolders();
    void writeRegistry();
    void writeShortcuts();
    void writeEnvironment();
    void writeServices();
    void writeAssociations();
    void writeIniFiles();
    void writeCustomActions();
    void writeSequences();
    void writeLaunchConditions();
    void writeSearches();
    void writeUpgrade();
    void writeArp();
    void writeUninstall();
    void writeTables();

    Props uninstallProps() const {
        Props p = props;
        p["Installed"] = "00:00:00";
        p["REMOVE"] = "ALL";
        p["ProductState"] = "5";
        return p;
    }
    std::string keyPathFile(const std::string& component) const {
        auto it = componentKeyPath.find(component);
        if (it == componentKeyPath.end()) return {};
        auto f = filePath.find(it->second);
        return f == filePath.end() ? std::string() : f->second;
    }
    void featuresOf(const std::string& component) {
        w.key("features").beginArray();
        if (auto it = componentFeatures.find(component); it != componentFeatures.end())
            for (auto& f : it->second) w.value(f);
        w.endArray();
    }
};

/// The environment variables that name folders of Windows or of the user: a [%NAME] of others (a token of a CI job, for
/// example) is reported as it is written.
bool isFolderVariable(const std::string& name) {
    static const char* const kNames[] = {
        "SystemDrive", "SystemRoot", "windir", "ComSpec", "ProgramFiles", "ProgramFiles(x86)", "ProgramW6432", "CommonProgramFiles",
        "CommonProgramFiles(x86)", "CommonProgramW6432", "ProgramData", "ALLUSERSPROFILE", "PUBLIC", "USERPROFILE", "HOMEDRIVE",
        "HOMEPATH", "APPDATA", "LOCALAPPDATA", "TEMP", "TMP"};
    return std::any_of(std::begin(kNames), std::end(kNames), [&](const char* n) { return iequals(n, name); });
}

/// A property can hold another one twice, which holds a third one twice, and so on: a value is cut at kMaxValue (or at the
/// length that it has in the package), and once all values have grown by kMaxGrown, texts stay as they are written.
constexpr size_t kMaxValue = 64 * 1024, kMaxGrown = 64 * 1024 * 1024;

std::string Inspector::format(const std::string& s) const {
    if (grown > kMaxGrown) return s;
    const size_t limit = std::max(kMaxValue, s.size());
    std::string out;
    for (size_t i = 0; i < s.size();) {
        if (out.size() > limit) break;
        if (s[i] != '[') {
            out += s[i++];
            continue;
        }
        // [\x] escapes one character; [~] is a NUL (kept, the callers interpret it).
        if (i + 3 < s.size() && s[i + 1] == '\\' && s[i + 3] == ']') {
            out += s[i + 2];
            i += 4;
            continue;
        }
        auto close = s.find(']', i + 1);
        if (close == std::string::npos) {
            out += s.substr(i);
            break;
        }
        std::string name = s.substr(i + 1, close - i - 1);
        i = close + 1;
        if (name == "~") {
            out += "[~]";
        } else if (!name.empty() && (name[0] == '#' || name[0] == '!')) {
            auto f = filePath.find(name.substr(1));
            if (f != filePath.end()) out += f->second;
        } else if (!name.empty() && name[0] == '$') {
            auto c = componentDir.find(name.substr(1));
            if (c != componentDir.end()) out += dirPath(c->second);
        } else if (!name.empty() && name[0] == '%') {
            // The report may be passed on: a package must not choose what of the environment goes into it.
            std::string variable = name.substr(1);
            if (!isFolderVariable(variable)) out += "[" + name + "]";
            else if (const char* e = std::getenv(variable.c_str())) out += e;
        } else {
            auto p = props.find(name);
            if (p != props.end()) out += p->second;
        }
    }
    if (out.size() > limit) {
        size_t end = limit;
        while (end > 0 && (uint8_t(out[end]) & 0xC0) == 0x80) --end;  // not inside a character
        out = out.substr(0, end) + "[...]";
    }
    if (out.size() > s.size()) grown += out.size() - s.size();
    return out;
}

std::string Inspector::dirPath(const std::string& id) const {
    if (auto d = dirs.find(id); d != dirs.end()) return d->second.path;
    if (auto p = props.find(id); p != props.end()) return withSlash(p->second);
    return {};
}

void Inspector::initMachineProperties() {
    OSVERSIONINFOEXW v{};
    v.dwOSVersionInfoSize = sizeof v;
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
    if (auto ntdll = GetModuleHandleW(L"ntdll.dll"))
        if (auto fn = reinterpret_cast<RtlGetVersionFn>(GetProcAddress(ntdll, "RtlGetVersion"))) fn(&v);
    // Windows Installer reports Windows 8.1 and later as VersionNT 603.
    std::string versionNT = v.dwMajorVersion >= 10 || (v.dwMajorVersion == 6 && v.dwMinorVersion >= 3)
                                ? "603"
                                : std::to_string(v.dwMajorVersion * 100 + v.dwMinorVersion);
    props["VersionNT"] = versionNT;
    if (win64) props["VersionNT64"] = versionNT;
    props["WindowsBuild"] = std::to_string(v.dwBuildNumber);
    props["ServicePackLevel"] = "0";
    props["MsiNTProductType"] = v.wProductType == VER_NT_WORKSTATION ? "1" : "3";
    props["VersionMsi"] = "5.00";
    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64) props["Msix64"] = "6";
    if (si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64) props["MsiArm64"] = "1";
    props["Intel"] = "6";
    wchar_t buf[256];
    DWORD n = 256;
    if (GetComputerNameW(buf, &n)) props["ComputerName"] = narrow(buf);
    n = 256;
    if (GetUserNameW(buf, &n)) props["LogonUser"] = narrow(buf);
    props["UserLanguageID"] = std::to_string(GetUserDefaultLangID());
    props["SystemLanguageID"] = std::to_string(GetSystemDefaultLangID());
}

void Inspector::initFolders() {
    auto& f = standardFolders;
    bool m = perMachine();
    f["ProgramFilesFolder"] = knownFolder(win64 ? FOLDERID_ProgramFilesX86 : FOLDERID_ProgramFiles);
    f["CommonFilesFolder"] = knownFolder(win64 ? FOLDERID_ProgramFilesCommonX86 : FOLDERID_ProgramFilesCommon);
    if (win64) {
        f["ProgramFiles64Folder"] = folder64(FOLDERID_ProgramFilesX64);
        f["CommonFiles64Folder"] = folder64(FOLDERID_ProgramFilesCommonX64);
        f["System64Folder"] = folder64(FOLDERID_System);
        f["SystemFolder"] = knownFolder(FOLDERID_SystemX86);
    } else {
        f["SystemFolder"] = knownFolder(FOLDERID_System);
    }
    if (redirectedPerUser) {
        // A dual-purpose package installed per-user (MSIINSTALLPERUSER=1) is redirected to the
        // user's Programs folder.
        for (auto name : {"ProgramFilesFolder", "ProgramFiles64Folder"}) f[name] = knownFolder(FOLDERID_UserProgramFiles);
        for (auto name : {"CommonFilesFolder", "CommonFiles64Folder"})
            f[name] = knownFolder(FOLDERID_UserProgramFilesCommon);
    }
    f["ProgramMenuFolder"] = knownFolder(m ? FOLDERID_CommonPrograms : FOLDERID_Programs);
    f["StartMenuFolder"] = knownFolder(m ? FOLDERID_CommonStartMenu : FOLDERID_StartMenu);
    f["StartupFolder"] = knownFolder(m ? FOLDERID_CommonStartup : FOLDERID_Startup);
    f["DesktopFolder"] = knownFolder(m ? FOLDERID_PublicDesktop : FOLDERID_Desktop);
    f["AdminToolsFolder"] = knownFolder(m ? FOLDERID_CommonAdminTools : FOLDERID_AdminTools);
    f["TemplateFolder"] = knownFolder(m ? FOLDERID_CommonTemplates : FOLDERID_Templates);
    f["AppDataFolder"] = knownFolder(FOLDERID_RoamingAppData);
    f["LocalAppDataFolder"] = knownFolder(FOLDERID_LocalAppData);
    f["CommonAppDataFolder"] = knownFolder(FOLDERID_ProgramData);
    f["PersonalFolder"] = knownFolder(FOLDERID_Documents);
    f["MyPicturesFolder"] = knownFolder(FOLDERID_Pictures);
    f["FavoritesFolder"] = knownFolder(FOLDERID_Favorites);
    f["SendToFolder"] = knownFolder(FOLDERID_SendTo);
    f["RecentFolder"] = knownFolder(FOLDERID_Recent);
    f["NetHoodFolder"] = knownFolder(FOLDERID_NetHood);
    f["PrintHoodFolder"] = knownFolder(FOLDERID_PrintHood);
    f["FontsFolder"] = knownFolder(FOLDERID_Fonts);
    f["WindowsFolder"] = knownFolder(FOLDERID_Windows);
    f["System16Folder"] = f["WindowsFolder"] + "system\\";
    wchar_t temp[MAX_PATH + 1];
    if (GetTempPathW(MAX_PATH + 1, temp)) f["TempFolder"] = withSlash(narrow(temp));
    f["WindowsVolume"] = f["WindowsFolder"].size() >= 3 ? f["WindowsFolder"].substr(0, 3) : "C:\\";
    for (auto& [k, v] : f) props[k] = v;
    props["ROOTDRIVE"] = f["WindowsVolume"];
}

void Inspector::resolveDirectories() {
    for (auto& [id, d] : dirs) d.path.clear();
    std::function<std::string(const std::string&, int)> resolve = [&](const std::string& id, int depth) -> std::string {
        auto it = dirs.find(id);
        if (it == dirs.end()) return dirPath(id);
        Dir& d = it->second;
        if (!d.path.empty()) return d.path;
        if (depth > 64) return d.path = "?\\";
        if (explicitProps.count(id) && !props[id].empty()) {
            d.origin = "property";
            return d.path = withSlash(props[id]);
        }
        if (auto sf = standardFolders.find(id); sf != standardFolders.end()) {
            d.origin = "standard";
            return d.path = sf->second;
        }
        if (d.parent.empty() || d.parent == id) {
            d.origin = "root";
            auto t = props.find("TARGETDIR");
            return d.path = withSlash(t != props.end() && !t->second.empty() ? t->second : props["ROOTDRIVE"]);
        }
        std::string parent = resolve(d.parent, depth + 1);
        std::string target = d.defaultDir.substr(0, d.defaultDir.find(':'));
        std::string name = longName(target);
        d.origin = "table";
        // Longer than any path of Windows: the folders below it would each have it again.
        if (parent.size() + name.size() > 32767) return d.path = "?\\";
        return d.path = (name.empty() || name == ".") ? parent : parent + name + "\\";
    };
    for (auto& [id, d] : dirs) resolve(id, 0);
    for (auto& [id, d] : dirs) props[id] = d.path;
}

void Inspector::applyPropertyActions(bool beforeCostFinalize) {
    // Type 51 (set a property) and 35 (set a directory) custom actions, in sequence order.
    struct Step {
        long long seq;
        std::string action, condition;
    };
    auto collect = [&](const char* table, long long limit, bool before) {
        std::vector<Step> out;
        for (auto& r : rowsOf(snap, table)) {
            long long seq = r.num("Sequence", -1);
            if (seq <= 0) continue;
            if (before ? seq >= limit : seq < limit) continue;
            out.push_back({seq, r["Action"], r["Condition"]});
        }
        std::sort(out.begin(), out.end(), [](auto& a, auto& b) { return a.seq < b.seq; });
        return out;
    };
    auto costFinalize = [&](const char* table) {
        auto t = snap.table(table);
        std::string s = t ? t->get("CostFinalize", "Sequence") : std::string();
        return s.empty() ? 1000LL : std::atoll(s.c_str());
    };
    std::vector<Step> steps;
    for (auto table : {"InstallUISequence", "InstallExecuteSequence"}) {
        auto part = collect(table, costFinalize(table), beforeCostFinalize);
        steps.insert(steps.end(), part.begin(), part.end());
    }
    auto ca = snap.table("CustomAction");
    if (!ca) return;
    for (auto& st : steps) {
        auto it = ca->rows.find(st.action);
        if (it == ca->rows.end()) continue;
        Row r{ca, &it->second};
        long long type = r.num("Type") & 0x3F;
        if (type != 51 && type != 35) continue;
        if (!evaluateCondition(st.condition, props)) continue;
        std::string target = r["Source"];
        if (opt.properties.count(target)) continue;  // explicit overrides win
        std::string value = format(r["Target"]);
        props[target] = type == 35 ? withSlash(value) : value;
        if (type == 35 || dirs.count(target)) explicitProps.insert(target);
    }
}

std::string Inspector::run() {
    // Scope: ALLUSERS / MSIINSTALLPERUSER, optionally overridden.
    std::string allusers = snap.property("ALLUSERS");
    packageScope = allusers == "1" ? "machine" : allusers == "2" ? "dual" : "user";
    if (opt.scope == "machine" || opt.scope == "user") effectiveScope = opt.scope;
    else if (packageScope == "dual") effectiveScope = snap.property("MSIINSTALLPERUSER") == "1" ? "user" : "machine";
    else effectiveScope = packageScope;
    redirectedPerUser = packageScope == "dual" && effectiveScope == "user";

    initMachineProperties();
    initFolders();
    if (auto t = snap.table("Property"))
        for (auto& [key, cells] : t->rows) {
            Row r{t, &cells};
            props[r["Property"]] = r["Value"];
            explicitProps.insert(r["Property"]);
        }
    props["ALLUSERS"] = perMachine() ? "1" : "";
    if (redirectedPerUser) props["MSIINSTALLPERUSER"] = "1";
    props["Privileged"] = perMachine() ? "1" : "";
    props["AdminUser"] = perMachine() ? "1" : "";
    if (props.find("INSTALLLEVEL") == props.end() || props["INSTALLLEVEL"].empty()) props["INSTALLLEVEL"] = "1";
    for (auto& [k, v] : opt.properties) {
        props[k] = v;
        explicitProps.insert(k);
    }

    for (auto& r : rowsOf(snap, "Directory")) dirs[r["Directory"]] = {r["Directory_Parent"], r["DefaultDir"], {}, {}};
    for (auto& r : rowsOf(snap, "CustomAction")) customActions.insert(r["Action"]);
    for (auto& r : rowsOf(snap, "Dialog")) dialogs.insert(r["Dialog"]);
    for (auto& r : rowsOf(snap, "Feature")) features.insert(r["Feature"]);
    for (auto& r : rowsOf(snap, "AppSearch")) searchedProperties.insert(r["Property"]);
    for (auto& r : rowsOf(snap, "Component")) {
        componentDir[r["Component"]] = r["Directory_"];
        componentKeyPath[r["Component"]] = r["KeyPath"];
        componentAttrs[r["Component"]] = int(r.num("Attributes"));
        if ((r.num("Attributes") & 16) || r.isNull("ComponentId")) stayingComponents.insert(r["Component"]);
    }
    for (auto& r : rowsOf(snap, "FeatureComponents")) componentFeatures[r["Component_"]].push_back(r["Feature_"]);

    // Directories, then the actions that set properties and directories before CostFinalize, then
    // the directories again with what those actions set.
    resolveDirectories();
    applyPropertyActions(true);
    for (auto& [k, v] : opt.properties) props[k] = v;
    resolveDirectories();
    for (auto& r : rowsOf(snap, "File")) {
        auto dir = componentDir[r["Component_"]];
        filePath[r["File"]] = dirPath(dir) + longName(r["FileName"]);
    }
    applyPropertyActions(false);

    w.beginObject();
    w.field("format", "kompou-inspect/1");
    writePackage();
    writeScope();
    writeDirectories();
    writeFeatures();
    writeComponents();
    writeFiles();
    writeFolders();
    writeRegistry();
    writeShortcuts();
    writeEnvironment();
    writeServices();
    writeAssociations();
    writeIniFiles();
    writeCustomActions();
    writeSequences();
    writeLaunchConditions();
    writeSearches();
    writeUpgrade();
    writeArp();
    writeUninstall();
    writeTables();
    w.endObject();
    return w.take();
}

// ------------------------------------------------------------------- sections

void Inspector::writePackage() {
    w.key("package").beginObject();
    w.field("path", packagePath);
    w.field("productName", snap.property("ProductName"));
    w.field("productVersion", snap.property("ProductVersion"));
    w.field("manufacturer", snap.property("Manufacturer"));
    w.field("productCode", snap.property("ProductCode"));
    w.field("upgradeCode", snap.property("UpgradeCode"));
    w.field("productLanguage", snap.property("ProductLanguage"));
    std::string tmpl = summaryText(snap, "Template");
    auto semi = tmpl.find(';');
    std::string platform = tmpl.substr(0, semi);
    w.field("platform", platform.empty() ? std::string("Intel") : platform);
    w.field("languages", semi == std::string::npos ? std::string() : tmpl.substr(semi + 1));
    w.field("codepage", summaryText(snap, "Codepage"));
    w.key("summary").beginObject();
    for (auto& [k, v] : snap.summary) w.key(k).raw(v);
    w.endObject();

    // Where the files come from (reference: "Media Table", "Word Count Summary"): cabinets in
    // the package ('#'), cabinet files next to it, or loose files (Word Count bit 1 clear).
    auto media = rowsOf(snap, "Media");
    std::sort(media.begin(), media.end(), [](const Row& a, const Row& b) { return a.num("DiskId") < b.num("DiskId"); });
    bool compressed = (std::atoi(summaryText(snap, "WordCount").c_str()) & 2) != 0;
    bool external = false;
    for (auto& m : media)
        if (!m["Cabinet"].empty() && m["Cabinet"][0] != '#') external = true;
    auto folder = fs::u8path(packagePath).parent_path();
    w.key("media").beginObject();
    w.field("layout", std::string(!compressed ? "uncompressed" : external ? "external" : "embedded"));
    w.key("cabinets").beginArray();
    for (auto& m : media) {
        auto cab = m["Cabinet"];
        if (cab.empty()) continue;
        bool embedded = cab[0] == '#';
        w.beginObject();
        w.field("diskId", m.num("DiskId"));
        w.field("lastSequence", m.num("LastSequence"));
        w.field("name", embedded ? cab.substr(1) : cab);
        w.field("embedded", embedded);
        // Only a file of the package's folder is looked for: not one that the name leads to elsewhere (on Windows a
        // \\server\share name would also sign in to that server).
        std::error_code ec;
        std::string relative = replaceAll(cab, "\\", "/");
        if (!embedded)
            w.field("present", isPathBelow(relative, true) && !hasLinkBelow(folder, fs::u8path(relative)) &&
                                   fs::is_regular_file(folder / fs::u8path(relative), ec));
        w.endObject();
    }
    w.endArray();
    w.endObject();
    w.endObject();
}

void Inspector::writeScope() {
    std::string wordCount = summaryText(snap, "WordCount");
    bool noElevation = (std::atoi(wordCount.c_str()) & 8) != 0;
    w.key("scope").beginObject();
    w.field("package", packageScope);
    w.field("effective", effectiveScope);
    w.field("canChoose", packageScope == "dual");
    w.field("allusers", snap.property("ALLUSERS"));
    w.field("msiInstallPerUser", snap.property("MSIINSTALLPERUSER"));
    w.field("elevationRequired", !noElevation);
    w.field("windows64", win64);
    w.endObject();

    w.key("properties").beginObject();
    for (auto& [k, v] : props) w.field(k, v);
    w.endObject();
    w.key("overrides").beginObject();
    for (auto& [k, v] : opt.properties) w.field(k, v);
    w.endObject();
}

void Inspector::writeDirectories() {
    w.key("directories").beginArray();
    for (auto& [id, d] : dirs) {
        w.beginObject();
        w.field("id", id);
        w.key("parent").stringOrNull(d.parent);
        w.field("defaultDir", d.defaultDir);
        w.field("path", d.path);
        w.field("origin", d.origin);
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeFeatures() {
    long long installLevel = std::atoll(props["INSTALLLEVEL"].c_str());
    std::map<std::string, std::vector<std::pair<long long, std::string>>> conditions;
    for (auto& r : rowsOf(snap, "Condition")) conditions[r["Feature_"]].push_back({r.num("Level"), r["Condition"]});
    std::map<std::string, std::vector<std::string>> featureComponents;
    for (auto& [c, fs] : componentFeatures)
        for (auto& f : fs) featureComponents[f].push_back(c);

    w.key("installLevel").value(installLevel);
    w.key("features").beginArray();
    for (auto& r : rowsOf(snap, "Feature")) {
        std::string id = r["Feature"];
        long long level = r.num("Level");
        w.beginObject();
        w.field("id", id);
        w.key("parent").stringOrNull(r["Feature_Parent"]);
        w.field("title", r["Title"]);
        w.field("description", r["Description"]);
        w.field("display", r.num("Display"));
        w.field("level", level);
        w.key("conditions").beginArray();
        for (auto& [lvl, cond] : conditions[id]) {
            bool hit = evaluateCondition(cond, props);
            if (hit) level = lvl;
            w.beginObject().field("level", lvl).field("condition", cond).field("result", hit).endObject();
        }
        w.endArray();
        w.field("effectiveLevel", level);
        w.field("selectedByDefault", level > 0 && level <= installLevel);
        long long a = r.num("Attributes");
        w.key("attributes").beginArray();
        if (a & 1) w.value("favorSource");
        if (a & 2) w.value("followParent");
        if (a & 4) w.value("favorAdvertise");
        if (a & 8) w.value("disallowAdvertise");
        if (a & 16) w.value("uiDisallowAbsent");
        if (a & 32) w.value("noUnsupportedAdvertise");
        w.endArray();
        w.field("required", (a & 16) != 0);
        w.key("directory").stringOrNull(r["Directory_"]);
        w.key("components").beginArray();
        for (auto& c : featureComponents[id]) w.value(c);
        w.endArray();
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeComponents() {
    w.key("components").beginArray();
    for (auto& r : rowsOf(snap, "Component")) {
        std::string id = r["Component"];
        int a = int(r.num("Attributes"));
        std::string cond = r["Condition"];
        w.beginObject();
        w.field("id", id);
        w.key("guid").stringOrNull(r["ComponentId"]);
        w.field("directory", r["Directory_"]);
        w.field("path", dirPath(r["Directory_"]));
        w.field("condition", cond);
        w.field("conditionResult", evaluateCondition(cond, props));
        w.key("attributes").beginArray();
        if (a & 1) w.value("sourceOnly");
        if (a & 2) w.value("optional");
        if (a & 8) w.value("sharedDllRefCount");
        if (a & 16) w.value("permanent");
        if (a & 64) w.value("transitive");
        if (a & 128) w.value("neverOverwrite");
        if (a & 256) w.value("64bit");
        if (a & 512) w.value("disableRegistryReflection");
        if (a & 1024) w.value("uninstallOnSupersedence");
        if (a & 2048) w.value("shared");
        w.endArray();
        w.field("win64", (a & 256) != 0);
        w.field("permanent", (a & 16) != 0);
        w.field("unmanaged", r.isNull("ComponentId"));
        w.key("keyPath").stringOrNull(r["KeyPath"]);
        w.field("keyPathKind", r.isNull("KeyPath") ? "directory" : (a & 4) ? "registry" : (a & 32) ? "odbc" : "file");
        featuresOf(id);
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeFiles() {
    std::set<std::string> fileIds;
    for (auto& r : rowsOf(snap, "File")) fileIds.insert(r["File"]);
    w.key("files").beginArray();
    for (auto& r : rowsOf(snap, "File")) {
        std::string id = r["File"];
        std::string version = r["Version"];
        long long a = r.num("Attributes");
        w.beginObject();
        w.field("id", id);
        w.field("component", r["Component_"]);
        w.field("name", longName(r["FileName"]));
        w.field("path", filePath[id]);
        w.field("size", r.num("FileSize"));
        if (fileIds.count(version)) {
            w.key("version").null();
            w.field("companionOf", version);
        } else {
            w.key("version").stringOrNull(version);
        }
        w.key("language").stringOrNull(r["Language"]);
        w.key("attributes").beginArray();
        if (a & 1) w.value("readOnly");
        if (a & 2) w.value("hidden");
        if (a & 4) w.value("system");
        if (a & 512) w.value("vital");
        if (a & 1024) w.value("checksum");
        w.endArray();
        w.endObject();
    }
    w.endArray();

    w.key("duplicateFiles").beginArray();
    for (auto& r : rowsOf(snap, "DuplicateFile")) {
        std::string source = r["File_"];
        std::string folder = r.isNull("DestFolder") ? componentDir[r["Component_"]] : r["DestFolder"];
        std::string name = r.isNull("DestName") ? fs_filename(filePath[source]) : longName(r["DestName"]);
        w.beginObject();
        w.field("id", r["FileKey"]);
        w.field("component", r["Component_"]);
        w.field("source", filePath[source]);
        w.field("path", dirPath(folder) + name);
        w.endObject();
    }
    w.endArray();

    // MoveFile: files already on the machine, copied or moved when the component is installed.
    w.key("moveFiles").beginArray();
    for (auto& r : rowsOf(snap, "MoveFile")) {
        std::string srcFolder = r["SourceFolder"], dstFolder = r["DestFolder"];
        auto it = props.find(srcFolder);
        std::string srcValue = it == props.end() ? std::string() : it->second;  // the full path of the file
        std::string src = r.isNull("SourceName") ? srcValue : dirPath(srcFolder) + r["SourceName"];
        std::string dst = dirPath(dstFolder) + (r.isNull("DestName") ? std::string() : longName(r["DestName"]));
        w.beginObject();
        w.field("id", r["FileKey"]);
        w.field("component", r["Component_"]);
        w.field("sourceFolder", srcFolder);
        w.field("source", src);
        w.field("destination", dst);
        w.field("move", r.num("Options") == 1);
        w.field("sourceKnown", !(r.isNull("SourceName") ? srcValue : dirPath(srcFolder)).empty());
        w.endObject();
    }
    w.endArray();

    w.key("fonts").beginArray();
    for (auto& r : rowsOf(snap, "Font")) {
        w.beginObject();
        w.field("file", r["File_"]);
        w.field("path", filePath[r["File_"]]);
        w.field("title", r["FontTitle"]);
        auto f = snap.table("File");
        w.field("component", f ? f->get(r["File_"], "Component_") : std::string());
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeFolders() {
    w.key("createFolders").beginArray();
    for (auto& r : rowsOf(snap, "CreateFolder")) {
        w.beginObject();
        w.field("component", r["Component_"]);
        w.field("directory", r["Directory_"]);
        w.field("path", dirPath(r["Directory_"]));
        w.endObject();
    }
    w.endArray();
    w.key("removeFiles").beginArray();
    for (auto& r : rowsOf(snap, "RemoveFile")) {
        long long mode = r.num("InstallMode");
        w.beginObject();
        w.field("id", r["FileKey"]);
        w.field("component", r["Component_"]);
        std::string dir = dirPath(r["DirProperty"]);
        if (r.isNull("FileName")) {
            w.field("path", dir);
            w.field("folder", true);
        } else {
            w.field("path", dir + longName(r["FileName"]));
            w.field("folder", false);
        }
        w.field("when", mode == 1 ? "install" : mode == 2 ? "uninstall" : "both");
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeRegistry() {
    auto rootName = [&](long long root, std::string& note) -> std::string {
        switch (root) {
            case -1:
                note = "per-installation root (-1)";
                return perMachine() ? "HKLM" : "HKCU";
            case 0:
                note = "HKCR";
                return perMachine() ? "HKLM\\Software\\Classes" : "HKCU\\Software\\Classes";
            case 1: return "HKCU";
            case 2: return "HKLM";
            case 3: return "HKU";
        }
        return "?";
    };
    // The key as a 32-bit component sees it on 64-bit Windows (registry redirection).
    auto actualKey = [&](const std::string& root, std::string key, bool component64) {
        std::string full = root + "\\" + key;
        if (!win64 || component64) return full;
        std::string lower = toLowerAscii(full);
        if (startsWith(lower, "hklm\\software\\classes\\")) {
            std::string rest = lower.substr(22);
            if (startsWith(rest, "clsid\\") || startsWith(rest, "interface\\") || rest == "clsid" || rest == "interface")
                return full.substr(0, 22) + "WOW6432Node\\" + full.substr(22);
            return full;
        }
        if (startsWith(lower, "hklm\\software\\")) return full.substr(0, 14) + "WOW6432Node\\" + full.substr(14);
        return full;
    };

    w.key("registry").beginArray();
    for (auto& r : rowsOf(snap, "Registry")) {
        std::string comp = r["Component_"];
        bool c64 = (componentAttrs[comp] & 256) != 0;
        std::string note;
        std::string root = rootName(r.num("Root"), note);
        std::string key = format(r["Key"]);
        std::string name = r["Name"];
        std::string raw = r["Value"];
        bool valueNull = r.isNull("Value");
        std::string type, action = "write", value;
        std::vector<std::string> list;
        std::string listMode;
        if (valueNull && (name == "+" || name == "-" || name == "*")) {
            type = "key";
            action = name == "+" ? "createKey" : name == "-" ? "deleteKeyOnUninstall" : "createKeyDeleteOnUninstall";
            name.clear();
        } else if (valueNull) {
            type = "key";
            action = "createKey";
        } else if (startsWith(raw, "#x") || startsWith(raw, "#X")) {
            type = "REG_BINARY";
            value = format(raw.substr(2));
        } else if (startsWith(raw, "#%")) {
            type = "REG_EXPAND_SZ";
            value = format(raw.substr(2));
        } else if (startsWith(raw, "##")) {
            type = "REG_SZ";
            value = format(raw.substr(1));
        } else if (startsWith(raw, "#")) {
            type = "REG_DWORD";
            value = format(raw.substr(1));
        } else if (raw.find("[~]") != std::string::npos) {
            type = "REG_MULTI_SZ";
            std::string f = format(raw);
            bool head = startsWith(f, "[~]"), tail = endsWith(f, "[~]") && f.size() > 3;
            listMode = head == tail ? "replace" : head ? "append" : "prepend";
            std::string body = f.substr(head ? 3 : 0);
            if (tail && body.size() >= 3) body = body.substr(0, body.size() - 3);
            size_t start = 0;
            for (;;) {
                auto pos = body.find("[~]", start);
                list.push_back(body.substr(start, pos == std::string::npos ? std::string::npos : pos - start));
                if (pos == std::string::npos) break;
                start = pos + 3;
            }
            value = join(list, "; ");
        } else {
            type = "REG_SZ";
            value = format(raw);
        }
        std::string lowerKey = toLowerAscii(actualKey(root, key, c64)) + "\\";
        if (valueNull && r["Name"] == "+") createdKeys[r["Registry"]] = lowerKey;
        if (!valueNull && !stayingComponents.count(comp)) removedValueKeys.insert(lowerKey);
        w.beginObject();
        w.field("id", r["Registry"]);
        w.field("component", comp);
        w.field("root", root);
        if (!note.empty()) w.field("rootNote", note);
        w.field("key", key);
        w.field("actualKey", actualKey(root, key, c64));
        w.field("view", win64 ? (c64 ? "64-bit" : "32-bit") : "32-bit");
        w.field("name", name);
        w.field("type", type);
        w.field("action", action);
        w.key("raw").stringOrNull(raw);
        w.field("value", value);
        if (!list.empty()) {
            w.key("list").beginArray();
            for (auto& x : list) w.value(x);
            w.endArray();
            w.field("listMode", listMode);
        }
        w.field("keyPath", componentKeyPath[comp] == r["Registry"]);
        w.endObject();
    }
    w.endArray();

    w.key("removeRegistry").beginArray();
    for (auto& r : rowsOf(snap, "RemoveRegistry")) {
        std::string comp = r["Component_"];
        std::string note;
        std::string root = rootName(r.num("Root"), note);
        std::string key = format(r["Key"]);
        std::string name = r["Name"];
        w.beginObject();
        w.field("id", r["RemoveRegistry"]);
        w.field("component", comp);
        w.field("root", root);
        w.field("key", key);
        w.field("actualKey", actualKey(root, key, (componentAttrs[comp] & 256) != 0));
        w.field("name", name == "-" ? std::string() : name);
        w.field("wholeKey", name == "-");
        w.endObject();
    }
    w.endArray();

    // MsiLockPermissionsEx: the security descriptor set on a file, folder, registry key or service.
    w.key("permissions").beginArray();
    for (auto& r : rowsOf(snap, "MsiLockPermissionsEx")) {
        std::string table = r["Table"], object = r["LockObject"], target, component;
        if (table == "File") {
            target = filePath[object];
            if (auto f = snap.table("File")) component = f->get(object, "Component_");
        } else if (table == "CreateFolder") {
            target = dirPath(object);
            for (auto& cf : rowsOf(snap, "CreateFolder"))
                if (cf["Directory_"] == object) component = cf["Component_"];
        } else if (table == "Registry") {
            if (auto t = snap.table("Registry")) {
                component = t->get(object, "Component_");
                std::string note;
                std::string root = rootName(std::atoll(t->get(object, "Root").c_str()), note);
                target = actualKey(root, format(t->get(object, "Key")), (componentAttrs[component] & 256) != 0);
            }
        } else if (table == "ServiceInstall") {
            if (auto t = snap.table("ServiceInstall")) {
                component = t->get(object, "Component_");
                target = format(t->get(object, "Name"));
            }
        }
        w.beginObject();
        w.field("id", r["MsiLockPermissionsEx"]);
        w.field("table", table);
        w.field("object", object);
        w.field("component", component);
        w.field("target", target);
        w.field("sddl", format(r["SDDLText"]));
        w.field("condition", r["Condition"]);
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeShortcuts() {
    w.key("shortcuts").beginArray();
    for (auto& r : rowsOf(snap, "Shortcut")) {
        std::string target = r["Target"];
        bool advertised = features.count(target) != 0;
        std::string comp = r["Component_"];
        long long show = r.num("ShowCmd", 1);
        w.beginObject();
        w.field("id", r["Shortcut"]);
        w.field("component", comp);
        w.field("path", dirPath(r["Directory_"]) + longName(r["Name"]) + ".lnk");
        w.field("advertised", advertised);
        w.field("target", advertised ? keyPathFile(comp) : format(target));
        w.field("rawTarget", target);
        w.field("arguments", format(r["Arguments"]));
        w.field("description", r["Description"]);
        w.field("workingDirectory", r.isNull("WkDir") ? std::string() : dirPath(r["WkDir"]));
        w.key("icon").stringOrNull(r["Icon_"]);
        w.field("show", show == 3 ? "maximized" : show == 7 ? "minimized" : "normal");
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeEnvironment() {
    w.key("environment").beginArray();
    for (auto& r : rowsOf(snap, "Environment")) {
        std::string n = r["Name"];
        size_t k = 0;
        bool setAlways = false, setIfAbsent = false, removeOnUninstall = false, removeOnInstall = false, system = false;
        for (; k < n.size() && strchr("=+-!*", n[k]); ++k) {
            switch (n[k]) {
                case '=': setAlways = true; break;
                case '+': setIfAbsent = true; break;
                case '-': removeOnUninstall = true; break;
                case '!': removeOnInstall = true; break;
                case '*': system = true; break;
            }
        }
        std::string value = format(r["Value"]);
        std::string part = "all";
        if (startsWith(value, "[~]")) {
            part = "last";
            value = value.substr(3);
            if (!value.empty() && value[0] == ';') value = value.substr(1);
        } else if (endsWith(value, "[~]")) {
            part = "first";
            value = value.substr(0, value.size() - 3);
            if (!value.empty() && value.back() == ';') value.pop_back();
        }
        w.beginObject();
        w.field("id", r["Environment"]);
        w.field("component", r["Component_"]);
        w.field("name", n.substr(k));
        w.field("scope", system ? "system" : "user");
        w.field("operation", removeOnInstall ? "remove" : setIfAbsent ? "setIfAbsent" : setAlways ? "set" : "set");
        w.field("part", part);
        w.field("value", value);
        w.field("raw", r["Value"]);
        w.field("removeOnUninstall", removeOnUninstall);
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeServices() {
    struct Control {
        std::string component, arguments;
        long long event = 0;
        bool wait = false;
    };
    std::map<std::string, std::vector<Control>> controls;
    for (auto& r : rowsOf(snap, "ServiceControl"))
        controls[toLowerAscii(format(r["Name"]))].push_back(
            {r["Component_"], r["Arguments"], r.num("Event"), r.num("Wait", 1) != 0});
    std::set<std::string> written;
    auto writeControls = [&](const std::string& lname) {
        w.key("onInstall").beginArray();
        for (auto& c : controls[lname]) {
            if (c.event & 1) w.value("start");
            if (c.event & 2) w.value("stop");
            if (c.event & 8) w.value("delete");
        }
        w.endArray();
        w.key("onUninstall").beginArray();
        for (auto& c : controls[lname]) {
            if (c.event & 16) w.value("start");
            if (c.event & 32) w.value("stop");
            if (c.event & 128) w.value("delete");
        }
        w.endArray();
    };
    w.key("services").beginArray();
    for (auto& r : rowsOf(snap, "ServiceInstall")) {
        std::string name = format(r["Name"]);
        std::string comp = r["Component_"];
        long long start = r.num("StartType", 3), type = r.num("ServiceType", 16);
        written.insert(toLowerAscii(name));
        w.beginObject();
        w.field("name", name);
        w.field("installed", true);
        w.field("displayName", format(r["DisplayName"]));
        w.field("description", format(r["Description"]));
        w.field("component", comp);
        w.field("executable", keyPathFile(comp));
        w.field("arguments", format(r["Arguments"]));
        w.field("startType", start == 2 ? "automatic" : start == 3 ? "manual" : start == 4 ? "disabled" : start == 0 ? "boot" : "system");
        w.field("type", (type & 0x20) ? "shareProcess" : "ownProcess");
        w.field("interactive", (type & 0x100) != 0);
        w.field("account", r.isNull("StartName") ? std::string("LocalSystem") : format(r["StartName"]));
        w.field("dependencies", replaceAll(r["Dependencies"], "[~]", ", "));
        writeControls(toLowerAscii(name));
        w.endObject();
    }
    for (auto& [lname, cs] : controls) {
        if (written.count(lname)) continue;
        w.beginObject();
        w.field("name", lname);
        w.field("installed", false);
        w.field("component", cs.empty() ? std::string() : cs[0].component);
        writeControls(lname);
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeAssociations() {
    std::map<std::string, std::vector<Row>> verbs;
    for (auto& r : rowsOf(snap, "Verb")) verbs[r["Extension_"]].push_back(r);
    auto progIds = snap.table("ProgId");
    w.key("fileAssociations").beginArray();
    for (auto& r : rowsOf(snap, "Extension")) {
        std::string ext = r["Extension"], comp = r["Component_"], progId = r["ProgId_"];
        std::string exe = keyPathFile(comp);
        w.beginObject();
        w.field("extension", "." + ext);
        w.field("component", comp);
        w.field("feature", r["Feature_"]);
        w.field("progId", progId);
        w.field("description", progIds ? progIds->get(progId, "Description") : std::string());
        w.field("contentType", r["MIME_"]);
        w.field("program", exe);
        auto& vs = verbs[ext];
        std::sort(vs.begin(), vs.end(), [](const Row& a, const Row& b) { return a.num("Sequence") < b.num("Sequence"); });
        w.key("verbs").beginArray();
        for (auto& v : vs) {
            w.beginObject();
            w.field("verb", v["Verb"]);
            w.field("label", v["Command"]);
            w.field("command", "\"" + exe + "\" " + format(v["Argument"]));
            w.endObject();
        }
        w.endArray();
        w.endObject();
    }
    w.endArray();

    w.key("comClasses").beginArray();
    for (auto& r : rowsOf(snap, "Class")) {
        std::string comp = r["Component_"];
        w.beginObject();
        w.field("clsid", r["CLSID"]);
        w.field("context", r["Context"]);
        w.field("component", comp);
        w.field("feature", r["Feature_"]);
        w.field("progId", r["ProgId_Default"]);
        // The version-independent ProgId: the ProgId row whose parent is the class's ProgId.
        std::string independent;
        if (!r.isNull("ProgId_Default"))
            for (auto& p : rowsOf(snap, "ProgId"))
                if (!p.isNull("ProgId_Parent") && p["ProgId_Parent"] == r["ProgId_Default"]) independent = p["ProgId"];
        if (independent.empty()) w.key("versionIndependentProgId").null();
        else w.field("versionIndependentProgId", independent);
        w.field("description", r["Description"]);
        w.field("server", keyPathFile(comp));
        w.field("threading", r["Argument"]);
        w.endObject();
    }
    w.endArray();

    w.key("typeLibraries").beginArray();
    for (auto& r : rowsOf(snap, "TypeLib")) {
        std::string comp = r["Component_"];
        long long v = r.num("Version");
        w.beginObject();
        w.field("libId", r["LibID"]);
        w.field("version", std::to_string(v >> 8) + "." + std::to_string(v & 0xFF));
        w.field("language", r.num("Language"));
        w.field("component", comp);
        w.field("feature", r["Feature_"]);
        w.field("description", r["Description"]);
        w.field("file", keyPathFile(comp));
        w.key("helpDirectory").stringOrNull(r.isNull("Directory_") ? std::string() : dirPath(r["Directory_"]));
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeIniFiles() {
    w.key("iniFiles").beginArray();
    for (auto& r : rowsOf(snap, "IniFile")) {
        long long action = r.num("Action");
        std::string dir = r.isNull("DirProperty") ? props["WindowsFolder"] : dirPath(r["DirProperty"]);
        w.beginObject();
        w.field("id", r["IniFile"]);
        w.field("component", r["Component_"]);
        w.field("path", dir + longName(r["FileName"]));
        w.field("section", format(r["Section"]));
        w.field("key", format(r["Key"]));
        w.field("value", format(r["Value"]));
        w.field("action", action == 1 ? "createLine" : action == 3 ? "addTag" : "addLine");
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeCustomActions() {
    struct KompouScript {
        std::string binary, data;
    };
    std::map<std::string, KompouScript> scripts;
    for (auto& r : rowsOf(snap, "KompouScript")) scripts[r["Action"]] = {r["Binary_"], r["Data"]};
    auto binaryText = [&](const std::string& name) {
        auto it = binaries.find(name);
        return it == binaries.end() ? std::string() : it->second;
    };
    struct Use {
        std::string table, condition;
        long long seq;
    };
    std::map<std::string, std::vector<Use>> uses;
    for (auto table : {"InstallUISequence", "InstallExecuteSequence", "AdminExecuteSequence", "AdvtExecuteSequence"})
        for (auto& r : rowsOf(snap, table)) uses[r["Action"]].push_back({table, r["Condition"], r.num("Sequence")});
    // Actions run from dialogs (ControlEvent DoAction).
    for (auto& r : rowsOf(snap, "ControlEvent"))
        if (r["Event"] == "DoAction") uses[r["Argument"]].push_back({"ControlEvent:" + r["Dialog_"] + "." + r["Control_"], r["Condition"], 0});

    Props un = uninstallProps();
    ConditionStates unStates{2, 3};
    w.key("customActions").beginArray();
    for (auto& r : rowsOf(snap, "CustomAction")) {
        std::string id = r["Action"], source = r["Source"], target = r["Target"];
        long long type = r.num("Type");
        long long base = type & 0x3F;
        std::string kind;
        bool kompou = false;
        switch (base) {
            case 1: kind = "DLL stored in the package (Binary table)"; break;
            case 2: kind = "EXE stored in the package (Binary table)"; break;
            case 5: kind = "JScript stored in the package"; break;
            case 6: kind = "VBScript stored in the package"; break;
            case 7: case 23: case 39: kind = "Nested installation"; break;
            case 17: kind = "DLL installed by this package"; break;
            case 18: kind = "EXE installed by this package"; break;
            case 19: kind = "Shows an error and stops the installation"; break;
            case 21: kind = "JScript file installed by this package"; break;
            case 22: kind = "VBScript file installed by this package"; break;
            case 34: kind = "Runs a program (command line, working folder)"; break;
            case 35: kind = "Sets a directory"; break;
            case 37: kind = "JScript text"; break;
            case 38: kind = "VBScript text"; break;
            case 50: kind = "Runs a program named by a property"; break;
            case 51: kind = "Sets a property"; break;
            case 53: kind = "JScript in a property"; break;
            case 54: kind = "VBScript in a property"; break;
            default: kind = "Type " + std::to_string(base); break;
        }
        std::string script, helperOf, actionData;
        if (base == 5 || base == 6) script = binaryText(source);
        if (base == 37 || base == 38) script = target;
        if (source == "KompouCaHost" && base == 1) {
            kompou = true;
            if (target == "ScheduleScript") {  // packages of kompou before CA host protocol 4
                helperOf = id.substr(0, id.rfind("_Schedule"));
                kind = "Kompou helper: passes the data of " + helperOf + " to the deferred action";
            } else if (target == "RunNative") {
                kind = "Kompou native action (firewall rule, configuration edit or scheduled task)";
            } else if (target == "CloseApplications") {
                kind = "Kompou native action: closes running programs (closeApplications)";
            } else {
                kind = "Kompou JavaScript custom action";
                if (auto s = scripts.find(id); s != scripts.end()) {
                    script = binaryText(s->second.binary);
                    actionData = s->second.data;
                }
            }
        } else if (base == 51 && source == "KompouCurrentAction") {
            kompou = true;
            helperOf = target;
            kind = "Kompou helper: selects the script of " + target;
        } else if (base == 51 && scripts.count(source) && id == source + "_Schedule" && target.rfind(source + "|~|", 0) == 0) {
            kompou = true;
            helperOf = source;
            kind = "Kompou helper: passes the data of " + source + " to the deferred action";
        }
        bool inScript = (type & 0x400) != 0;
        std::string execution = !inScript ? "immediate" : (type & 0x100) ? "rollback" : (type & 0x200) ? "commit" : "deferred";
        std::string detail;
        if (base == 51 || base == 35) detail = source + " = " + target + "  (\u2192 " + format(target) + ")";
        else if (base == 19) detail = format(target);
        else if (base == 34 || base == 50 || base == 18 || base == 2) detail = format(target);

        w.beginObject();
        w.field("id", id);
        w.field("type", type);
        w.field("kind", kind);
        w.field("kompou", kompou);
        if (!helperOf.empty()) w.field("helperOf", helperOf);
        w.field("source", source);
        w.field("target", target);
        w.field("detail", detail);
        w.field("execution", execution);
        w.field("elevated", inScript && (type & 0x800) != 0);
        w.field("ignoreExitCode", (type & 0x40) != 0);
        w.field("hidesData", (type & 0x2000) != 0);  // msidbCustomActionTypeHideTarget: target / CustomActionData not logged
        w.field("async", (type & 0x80) != 0);
        w.field("win64", (type & 0x1000) != 0);
        if (!script.empty()) w.field("script", script);
        if (!actionData.empty()) {
            w.field("actionData", actionData);
            w.field("actionDataResolved", format(actionData));
        }
        w.key("scheduled").beginArray();
        for (auto& u : uses[id]) {
            w.beginObject();
            w.field("table", u.table);
            w.field("sequence", u.seq);
            w.field("condition", u.condition);
            w.field("onInstall", evaluateCondition(u.condition, props));
            w.field("onUninstall", evaluateCondition(u.condition, un, unStates));
            w.endObject();
        }
        w.endArray();
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeSequences() {
    Props un = uninstallProps();
    ConditionStates unStates{2, 3};
    auto& descriptions = standardActionDescriptions();
    w.key("sequences").beginObject();
    for (auto table : {"InstallUISequence", "InstallExecuteSequence"}) {
        auto rs = rowsOf(snap, table);
        if (rs.empty()) continue;
        std::sort(rs.begin(), rs.end(), [](const Row& a, const Row& b) { return a.num("Sequence") < b.num("Sequence"); });
        w.key(table).beginArray();
        for (auto& r : rs) {
            std::string action = r["Action"], cond = r["Condition"];
            long long seq = r.num("Sequence");
            std::string kind = customActions.count(action) ? "custom" : dialogs.count(action) ? "dialog" : "standard";
            w.beginObject();
            w.field("action", action);
            w.field("sequence", seq);
            w.field("condition", cond);
            w.field("kind", kind);
            auto d = descriptions.find(action);
            w.field("description", d != descriptions.end() ? d->second : std::string());
            if (seq < 0) {
                w.field("special", seq == -1 ? "success" : seq == -2 ? "cancel" : seq == -3 ? "error" : "suspend");
                w.key("onInstall").null();
                w.key("onUninstall").null();
            } else {
                w.field("onInstall", evaluateCondition(cond, props));
                w.field("onUninstall", evaluateCondition(cond, un, unStates));
            }
            w.endObject();
        }
        w.endArray();
    }
    w.endObject();
}

void Inspector::writeLaunchConditions() {
    auto refsSearch = [&](const std::string& cond) {
        for (auto& p : searchedProperties)
            if (cond.find(p) != std::string::npos) return true;
        return false;
    };
    w.key("launchConditions").beginArray();
    for (auto& r : rowsOf(snap, "LaunchCondition")) {
        std::string cond = r["Condition"];
        w.beginObject();
        w.field("condition", cond);
        w.field("message", format(r["Description"]));
        w.field("passesHere", evaluateCondition(cond, props));
        w.field("dependsOnSearch", refsSearch(cond));
        w.endObject();
    }
    w.endArray();
}

void Inspector::writeSearches() {
    auto rootName = [](long long r) {
        switch (r & 0xF) {
            case 0: return "HKCR";
            case 1: return "HKCU";
            case 2: return "HKLM";
            case 3: return "HKU";
        }
        return "?";
    };
    auto reg = snap.table("RegLocator");
    auto dr = snap.table("DrLocator");
    auto comp = snap.table("CompLocator");
    auto ini = snap.table("IniLocator");
    auto sig = snap.table("Signature");
    w.key("searches").beginArray();
    for (auto& r : rowsOf(snap, "AppSearch")) {
        std::string s = r["Signature_"];
        std::string kind, detail;
        auto rowFor = [&](const SnapshotTable* t) -> const std::vector<SnapshotCell>* {
            if (!t) return nullptr;
            for (auto& [key, cells] : t->rows)
                if (Row{t, &cells}["Signature_"] == s) return &cells;
            return nullptr;
        };
        if (auto rc = rowFor(reg)) {
            Row x{reg, rc};
            long long type = x.num("Type");
            kind = "registry";
            detail = std::string(rootName(x.num("Root"))) + "\\" + format(x["Key"]) + " : " +
                     (x["Name"].empty() ? std::string("(Default)") : x["Name"]) +
                     ((type & 3) == 2 ? "  (value)" : (type & 3) == 1 ? "  (file path)" : "  (folder path)") +
                     ((type & 16) ? "  [64-bit view]" : "");
        } else if (auto dc = rowFor(dr)) {
            Row x{dr, dc};
            kind = "folder";
            detail = format(x["Path"]) + (x["Parent"].empty() ? "" : "  (under " + x["Parent"] + ")") + "  depth " +
                     std::to_string(x.num("Depth"));
        } else if (auto cc = rowFor(comp)) {
            Row x{comp, cc};
            kind = "component";
            detail = "installed component " + x["ComponentId"];
        } else if (auto ic = rowFor(ini)) {
            Row x{ini, ic};
            kind = "ini";
            detail = x["FileName"] + " [" + x["Section"] + "] " + x["Key"];
        } else {
            kind = "other";
        }
        if (sig) {
            if (auto it = sig->rows.find(s); it != sig->rows.end()) {
                Row x{sig, &it->second};
                detail += "  file " + longName(x["FileName"]);
                if (!x["MinVersion"].empty()) detail += " >= " + x["MinVersion"];
                if (!x["MaxVersion"].empty()) detail += " <= " + x["MaxVersion"];
            }
        }
        w.beginObject();
        w.field("property", r["Property"]);
        w.field("signature", s);
        w.field("kind", kind);
        w.field("detail", detail);
        w.endObject();
    }
    w.endArray();
}

/// Compares dotted versions numerically (missing fields are 0).
int compareVersions(const std::string& a, const std::string& b) {
    auto pa = split(a, '.'), pb = split(b, '.');
    for (size_t i = 0; i < std::max(pa.size(), pb.size()); ++i) {
        long long x = i < pa.size() ? std::atoll(pa[i].c_str()) : 0, y = i < pb.size() ? std::atoll(pb[i].c_str()) : 0;
        if (x != y) return x < y ? -1 : 1;
    }
    return 0;
}

void Inspector::writeUpgrade() {
    std::string version = snap.property("ProductVersion");
    std::string upgradeCode = snap.property("UpgradeCode");
    bool removesOlder = false, blocksDowngrade = false;
    std::set<std::string> blockingProps;
    for (auto& r : rowsOf(snap, "LaunchCondition")) blockingProps.insert(r["Condition"]);
    for (auto& r : rowsOf(snap, "CustomAction"))
        if ((r.num("Type") & 0x3F) == 19)
            for (auto table : {"InstallExecuteSequence", "InstallUISequence"})
                if (auto t = snap.table(table))
                    if (t->rows.count(r["Action"])) blockingProps.insert(t->get(r["Action"], "Condition"));
    auto blockedBy = [&](const std::string& prop) {
        for (auto& c : blockingProps)
            if (c.find(prop) != std::string::npos) return true;
        return false;
    };

    w.key("upgrade").beginObject();
    w.key("rules").beginArray();
    for (auto& r : rowsOf(snap, "Upgrade")) {
        long long a = r.num("Attributes");
        bool onlyDetect = (a & 2) != 0;
        std::string min = r["VersionMin"], max = r["VersionMax"];
        bool minInc = (a & 256) != 0, maxInc = (a & 512) != 0;
        std::string range;
        if (!min.empty()) range += (minInc ? ">= " : "> ") + min;
        if (!max.empty()) range += (range.empty() ? "" : " and ") + std::string(maxInc ? "<= " : "< ") + max;
        if (range.empty()) range = "any version";
        bool sameFamily = iequals(r["UpgradeCode"], upgradeCode);
        bool newerRange = !min.empty() && compareVersions(min, version) >= 0;
        std::string prop = r["ActionProperty"];
        std::string meaning;
        if (!onlyDetect) {
            removesOlder = true;
            meaning = "Removes installed products in this range (major upgrade)";
        } else if (sameFamily && newerRange) {
            bool blocked = blockedBy(prop);
            blocksDowngrade = blocksDowngrade || blocked;
            meaning = blocked ? "Detects a newer installed version and stops (downgrade blocked)"
                              : "Detects a newer installed version (sets " + prop + ")";
        } else {
            meaning = "Detects installed products in this range (sets " + prop + ")";
        }
        w.beginObject();
        w.field("upgradeCode", r["UpgradeCode"]);
        w.field("sameUpgradeCode", sameFamily);
        w.key("versionMin").stringOrNull(min);
        w.key("versionMax").stringOrNull(max);
        w.field("range", range);
        w.field("language", r["Language"]);
        w.field("onlyDetect", onlyDetect);
        w.field("migrateFeatures", (a & 1) != 0);
        w.field("ignoreRemoveFailure", (a & 4) != 0);
        w.field("actionProperty", prop);
        w.field("removeProperties", r["Remove"]);
        w.field("meaning", meaning);
        w.endObject();
    }
    w.endArray();
    w.field("removesOlderVersions", removesOlder);
    w.field("blocksDowngrade", blocksDowngrade);
    std::string rep;
    if (auto t = snap.table("InstallExecuteSequence"); t && t->rows.count("RemoveExistingProducts")) {
        auto seq = std::atoll(t->get("RemoveExistingProducts", "Sequence").c_str());
        auto at = [&](const char* a) {
            auto s = t->get(a, "Sequence");
            return s.empty() ? -1LL : std::atoll(s.c_str());
        };
        if (at("InstallInitialize") >= 0 && seq < at("InstallInitialize"))
            rep = "early: the old version is removed completely before the new one is installed";
        else if (at("InstallFinalize") >= 0 && seq > at("InstallFinalize"))
            rep = "late: the new version is installed first, then the old one is removed (files in both stay)";
        else
            rep = "inside the installation script: the old version is removed during the installation";
        w.field("removeExistingProducts", seq);
    } else {
        w.key("removeExistingProducts").null();
    }
    w.field("removeTiming", rep);
    w.endObject();
}

void Inspector::writeArp() {
    std::string code = snap.property("ProductCode");
    bool m = perMachine();
    std::string platform = summaryText(snap, "Template");
    bool package32 = platform.empty() || startsWith(platform, "Intel;") || platform == "Intel";
    // Windows Installer writes the entry under HKLM for per-user installations too (in the 32-bit
    // view for a 32-bit package); the user's own registration is under HKCU\Software\Microsoft\Installer.
    std::string key = std::string("HKLM\\Software\\") + (win64 && package32 ? "WOW6432Node\\" : "") +
                      "Microsoft\\Windows\\CurrentVersion\\Uninstall\\" + code;
    w.key("arp").beginObject();
    w.field("registryKey", key);
    w.field("displayName", snap.property("ProductName"));
    w.field("displayVersion", snap.property("ProductVersion"));
    w.field("publisher", snap.property("Manufacturer"));
    w.field("visible", snap.property("ARPSYSTEMCOMPONENT").empty());
    w.field("canModify", snap.property("ARPNOMODIFY").empty());
    w.field("canRepair", snap.property("ARPNOREPAIR").empty());
    w.field("canRemove", snap.property("ARPNOREMOVE").empty());
    w.key("properties").beginObject();
    if (auto t = snap.table("Property"))
        for (auto& [k, cells] : t->rows)
            if (startsWith(k, "ARP")) w.field(k, format(Row{t, &cells}["Value"]));
    w.endObject();
    w.key("bookkeeping").beginArray();
    w.value("The package is cached in " + props["WindowsFolder"] + "Installer\\ (random name) for repair and uninstall");
    w.value(std::string("The product is registered under ") +
            (m ? "HKLM\\SOFTWARE\\Classes\\Installer\\Products" : "HKCU\\Software\\Microsoft\\Installer\\Products") +
            " and the component paths under HKLM\\SOFTWARE\\Microsoft\\Windows\\CurrentVersion\\Installer\\UserData");
    w.endArray();
    w.endObject();
}

void Inspector::writeUninstall() {
    struct Item {
        std::string kind, text, component;
    };
    std::vector<Item> leftovers;
    std::set<std::string> permanent, unmanaged;
    for (auto& r : rowsOf(snap, "Component")) {
        if (r.num("Attributes") & 16) permanent.insert(r["Component"]);
        if (r.isNull("ComponentId")) unmanaged.insert(r["Component"]);
    }
    for (auto& c : permanent) leftovers.push_back({"component", "Permanent component: everything it installs stays", c});
    for (auto& c : unmanaged) leftovers.push_back({"component", "Component without a GUID: Windows Installer never removes it", c});
    for (auto& r : rowsOf(snap, "Component"))
        if (r.num("Attributes") & 8)
            leftovers.push_back({"component", "Shared DLL reference count: the key file stays while other products use it", r["Component"]});
    for (auto& r : rowsOf(snap, "Environment")) {
        std::string n = r["Name"];
        size_t k = n.find_first_not_of("=+-!*");
        std::string prefix = n.substr(0, k), name = k == std::string::npos ? std::string() : n.substr(k);
        if (prefix.find('-') == std::string::npos && prefix.find('!') == std::string::npos)
            leftovers.push_back({"environment", "Environment variable " + name + " is not removed on uninstall", r["Component_"]});
    }
    // Windows Installer deletes a key that is empty once it has removed a value of it, or of a key below it, also one
    // that a "+" row created. A created key without such a value stays, even when it is empty (measured on Windows 11).
    for (auto& r : rowsOf(snap, "Registry")) {
        auto created = createdKeys.find(r["Registry"]);
        if (created == createdKeys.end()) continue;
        auto below = removedValueKeys.lower_bound(created->second);
        bool emptied = !stayingComponents.count(r["Component_"]) && below != removedValueKeys.end() && startsWith(*below, created->second);
        leftovers.push_back({"registry", "Key " + format(r["Key"]) +
                                             (emptied ? " is deleted on uninstall only when nothing else is in it"
                                                      : " is created but not deleted on uninstall, even when it is empty"),
                             r["Component_"]});
    }
    std::map<std::string, long long> controlEvents;
    for (auto& r : rowsOf(snap, "ServiceControl")) controlEvents[toLowerAscii(format(r["Name"]))] |= r.num("Event");
    for (auto& r : rowsOf(snap, "ServiceInstall")) {
        std::string name = format(r["Name"]);
        if (!(controlEvents[toLowerAscii(name)] & 128))
            leftovers.push_back({"service", "Service " + name + " has no ServiceControl row that deletes it on uninstall", r["Component_"]});
    }
    for (auto& r : rowsOf(snap, "CustomAction")) {
        long long type = r.num("Type");
        // The native actions of Kompou undo themselves on uninstall.
        if ((type & 0x400) && !(type & 0x300) && !(r["Source"] == "KompouCaHost" && r["Target"] == "RunNative"))
            leftovers.push_back({"customAction", "Deferred custom action " + r["Action"] +
                                                     ": what it changes is only undone if another action does it on uninstall",
                                 {}});
    }

    bool cleansFolders = false;
    for (auto& r : rowsOf(snap, "RemoveFile"))
        if (r.num("InstallMode") & 2) cleansFolders = true;

    w.key("uninstall").beginObject();
    w.key("leftovers").beginArray();
    for (auto& l : leftovers) {
        w.beginObject().field("kind", l.kind).field("text", l.text).field("component", l.component).endObject();
    }
    w.endArray();
    w.key("notes").beginArray();
    w.value("Files, registry values, shortcuts and folders installed by the package are removed with their components.");
    if (!cleansFolders)
        w.value("Files the application creates later (settings, logs) are not removed: there is no RemoveFile row for uninstall.");
    w.endArray();
    w.endObject();
}

void Inspector::writeTables() {
    static const std::set<std::string> covered = {
        "Property", "Directory", "Feature", "FeatureComponents", "Component", "File", "DuplicateFile", "Font",
        "CreateFolder", "RemoveFile", "Registry", "RemoveRegistry", "Shortcut", "Environment", "ServiceInstall",
        "ServiceControl", "Extension", "Verb", "ProgId", "MIME", "Class", "IniFile", "CustomAction", "KompouScript",
        "InstallUISequence", "InstallExecuteSequence", "LaunchCondition", "AppSearch", "RegLocator", "DrLocator",
        "CompLocator", "IniLocator", "Signature", "Upgrade", "Condition", "Dialog", "Control", "ControlEvent",
        "ControlCondition", "EventMapping", "TextStyle", "UIText", "RadioButton", "CheckBox", "ComboBox", "ListBox",
        "ListView", "Billboard", "BBControl", "ActionText", "Error", "Binary", "Icon", "Media", "MsiFileHash",
        "MsiLockPermissionsEx", "TypeLib", "MoveFile"};
    w.key("tables").beginArray();
    for (auto& [name, t] : snap.tables) {
        w.beginObject();
        w.field("name", name);
        w.field("rows", t.rows.size());
        w.field("covered", covered.count(name) != 0);
        w.endObject();
    }
    w.endArray();
}

} // namespace

std::string inspectJson(const Snapshot& snapshot, const std::string& packagePath, const InspectOptions& opt,
                        const std::map<std::string, std::string>& binaries) {
    Inspector in(snapshot, packagePath, opt, binaries);
    return in.run();
}

std::set<std::string> scriptBinaryNames(const Snapshot& snapshot) {
    std::set<std::string> names;
    for (auto& r : rowsOf(snapshot, "KompouScript")) names.insert(r["Binary_"]);
    for (auto& r : rowsOf(snapshot, "CustomAction")) {
        long long base = r.num("Type") & 0x3F;
        if (base == 5 || base == 6) names.insert(r["Source"]);
    }
    return names;
}

std::string inspectPackageJson(const std::string& msiPath, const InspectOptions& opt) {
    auto snapshot = readSnapshot(msiPath);
    std::map<std::string, std::string> binaries;
    auto names = scriptBinaryNames(snapshot);
    if (!names.empty()) {
        binaries = readBinaryStreams(msiPath, names);
        // Scripts are text; drop anything that is not (or is too large to show).
        for (auto it = binaries.begin(); it != binaries.end();) {
            bool text = it->second.size() < (1u << 20) && it->second.find('\0') == std::string::npos;
            it = text ? std::next(it) : binaries.erase(it);
        }
    }
    return inspectJson(snapshot, msiPath, opt, binaries);
}

} // namespace kompou::msi
