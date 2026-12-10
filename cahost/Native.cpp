// Kompou custom action host (0BSD, see cahost/LICENSE): native actions.
//
// Firewall rules, configuration file edits and scheduled tasks of a component, and programs to
// close before the files change. kompou embeds their settings in this DLL when it builds the
// package (RCDATA resource KOMPOU_NATIVE, a JSON object):
//
//   { "entries": { "<id>": { "kind": "firewall" | "configEdit" | "scheduledTask" | "closeApplication",
//                           "spec": { ...settings... }, "formatted": ["name", ...] } } }
//
// Entry points (CustomAction.Target):
//   RunNative          deferred, rollback and commit actions. CustomActionData, set by a Type 51
//                      action (Windows Installer resolves the [references]):
//                        <id>|~|<install|remove>|~|[RollbackDisabled]|~|[UpgradeCode]|~|<value>...
//                      one value per "formatted" setting, empty when the setting has no reference
//                      (it is then taken from the embedded settings, never from CustomActionData).
//                      Commit: commit|~|commit|~|[RollbackDisabled]|~|[UpgradeCode]
//   CloseApplications  immediate: closes the running programs of the closeApplication entries.
//
// Rollback: an action run in rollback mode undoes its direction (a rule that was added is removed,
// a removed task is registered again, an edited file gets its backup back). Configuration edits
// keep what they replaced under Software\Kompou\ConfigEdits\<UpgradeCode> (HKLM for per-machine
// installations, readable by SYSTEM and Administrators only; HKCU for per-user ones) to put it back
// on uninstall; "<id>.state" tells whether the running installation has yet to commit the edit, and
// "<id>.copy" (REG_BINARY) holds the content of the file before the edit until the commit action
// deletes it. ("<id>.backup", the name of a file "<file>.kompou-backup" next to the edited file, is
// what CA hosts before protocol 4 wrote; this host leaves those values to them.)
//
// As LocalSystem, configuration edits only touch files that a user cannot redirect
// (checkFileForSystem in ConfigEdit.cpp); firewall rules and scheduled tasks refuse settings that
// resolved to nothing where the definition gave a value, and names that would replace what Windows
// owns (firewall rules of Windows, tasks under \Microsoft).
#include <windows.h>
#include <msi.h>
#include <msiquery.h>
#include <netfw.h>
#include <taskschd.h>
#include <aclapi.h>
#include <sddl.h>
#include <tlhelp32.h>

#include "ConfigEdit.h"
#include "Util.h"
#include <choc/text/choc_JSON.h>

#include <algorithm>
#include <map>
#include <string>
#include <vector>

using namespace kompou::cahost;

namespace {

const std::string kSep = "|~|";

std::vector<std::string> splitData(const std::string& s) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        size_t p = s.find(kSep, start);
        out.push_back(s.substr(start, p == std::string::npos ? std::string::npos : p - start));
        if (p == std::string::npos) return out;
        start = p + kSep.size();
    }
}

struct ComInit {
    bool uninit = false;
    ComInit() { uninit = SUCCEEDED(CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED)); }
    ~ComInit() { if (uninit) CoUninitialize(); }
};

template <typename T>
struct Com {
    T* p = nullptr;
    Com() = default;
    Com(const Com&) = delete;
    Com& operator=(const Com&) = delete;
    ~Com() { if (p) p->Release(); }
    T** put() {
        if (p) p->Release();
        p = nullptr;
        return &p;
    }
    T* operator->() const { return p; }
};

struct Bstr {
    BSTR b = nullptr;
    explicit Bstr(const std::string& s) : b(nullptr) {
        auto w = widen(s);
        b = SysAllocStringLen(w.data(), UINT(w.size()));
    }
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr() { SysFreeString(b); }
};

std::string hr(HRESULT h) {
    char b[32];
    snprintf(b, sizeof b, "0x%08lX", static_cast<unsigned long>(h));
    return b;
}

/// The settings of an entry, with the [references] resolved.
struct Entry {
    std::string id, kind;
    choc::value::Value spec;
    std::map<std::string, std::string> values;  // resolved settings

    std::string get(const std::string& key) const {
        auto it = values.find(key);
        if (it != values.end()) return it->second;
        if (spec.hasObjectMember(key) && spec[key].isString()) return std::string(spec[key].getString());
        return {};
    }
    bool flag(const std::string& key) const { return spec.hasObjectMember(key) && spec[key].isBool() && spec[key].getBool(); }
};

bool loadEntries(MSIHANDLE install, choc::value::Value& out) {
    std::string text = resourceText(L"KOMPOU_NATIVE");
    if (text.empty()) {
        log(install, "this host DLL has no embedded native settings (it was not prepared by kompou build)");
        return false;
    }
    try {
        out = choc::json::parse(text);
        return out.hasObjectMember("entries");
    } catch (const std::exception& e) {
        log(install, std::string("invalid embedded native settings: ") + e.what());
        return false;
    }
}

/// Finds entry `id` and takes the resolved values of its settings from `data` (from index 4).
bool entryFor(MSIHANDLE install, const std::vector<std::string>& data, Entry& e) {
    choc::value::Value all;
    if (!loadEntries(install, all)) return false;
    auto entries = all["entries"];
    if (!entries.hasObjectMember(data[0])) {
        log(install, "no embedded settings for native action '" + data[0] + "'");
        return false;
    }
    auto x = entries[data[0]];
    e.id = data[0];
    e.kind = std::string(x["kind"].getString());
    e.spec = choc::value::Value(x["spec"]);
    auto formatted = x["formatted"];
    // One field per formatted setting. A resolved value that contains the separator would shift
    // the fields after it into the wrong settings: refuse it instead.
    if (data.size() != 4 + size_t(formatted.size())) {
        log(install, "the CustomActionData of native action '" + e.id + "' has " + std::to_string(data.size()) + " fields, not " +
                         std::to_string(4 + formatted.size()) + " (does a resolved value contain \"" + kSep + "\"?)");
        return false;
    }
    for (uint32_t i = 0; i < formatted.size(); ++i) {
        std::string key(formatted[i].getString());
        std::string tmpl = e.spec.hasObjectMember(key) && e.spec[key].isString() ? std::string(e.spec[key].getString()) : "";
        // Only settings with a [reference] come from CustomActionData.
        if (tmpl.find('[') != std::string::npos) e.values[key] = data[4 + i];
    }
    return true;
}

bool runningAsSystem() {
    HANDLE token = nullptr;
    if (!OpenThreadToken(GetCurrentThread(), TOKEN_QUERY, TRUE, &token) && !OpenProcessToken(GetCurrentProcess(), TOKEN_QUERY, &token))
        return false;
    char buf[256];
    DWORD len = 0;
    bool system = false;
    if (GetTokenInformation(token, TokenUser, buf, sizeof buf, &len))
        system = IsWellKnownSid(reinterpret_cast<TOKEN_USER*>(buf)->User.Sid, WinLocalSystemSid) != FALSE;
    CloseHandle(token);
    return system;
}

// =================================================================== firewall
void removeRules(INetFwRules* rules, const std::string& name) {
    for (int i = 0; i < 100; ++i) {
        Com<INetFwRule> r;
        if (FAILED(rules->Item(Bstr(name).b, r.put()))) return;
        if (FAILED(rules->Remove(Bstr(name).b))) return;
    }
}

/// A rule of Windows (or of another product that ships with it) has this name: its group is an
/// indirect string such as "@FirewallAPI.dll,-28752". Replacing or removing it is never meant.
bool windowsRule(INetFwRules* rules, const std::string& name) {
    Com<INetFwRule> r;
    if (FAILED(rules->Item(Bstr(name).b, r.put()))) return false;
    BSTR group = nullptr;
    bool system = SUCCEEDED(r->get_Grouping(&group)) && group && group[0] == L'@';
    SysFreeString(group);
    return system;
}

/// A setting that the definition gave (with a [reference]) but that resolved to nothing: a rule
/// without its program or port would cover every program or every port.
bool resolvedEmpty(const Entry& e, const char* key) {
    return e.spec.hasObjectMember(key) && e.spec[key].isString() && !std::string(e.spec[key].getString()).empty() && e.get(key).empty();
}

bool firewall(MSIHANDLE install, const Entry& e, bool add, std::string& error) {
    ComInit com;
    Com<INetFwPolicy2> policy;
    HRESULT h = CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2),
                                 reinterpret_cast<void**>(policy.put()));
    Com<INetFwRules> rules;
    if (SUCCEEDED(h)) h = policy->get_Rules(rules.put());
    if (FAILED(h)) {
        error = "cannot open the Windows Firewall settings (" + hr(h) + ")";
        return false;
    }
    std::string name = e.get("name");
    if (name.empty()) {
        error = "the rule name is empty";
        return false;
    }
    if (windowsRule(rules.p, name)) {
        error = "'" + name + "' is the name of a firewall rule of Windows; it is left as it is";
        return false;
    }
    removeRules(rules.p, name);
    if (!add) {
        log(install, "removed firewall rule '" + name + "'");
        return true;
    }
    for (const char* key : {"program", "port"})
        if (resolvedEmpty(e, key)) {
            error = std::string("`") + key + "` resolved to an empty value; the rule would apply to every " + (key[1] == 'r' ? "program" : "port");
            return false;
        }
    Com<INetFwRule> rule;
    h = CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwRule), reinterpret_cast<void**>(rule.put()));
    if (FAILED(h)) {
        error = "cannot create a firewall rule (" + hr(h) + ")";
        return false;
    }
    std::string protocol = e.get("protocol"), port = e.get("port"), program = e.get("program");
    std::string step;
    auto check = [&](HRESULT r, const char* what) {
        if (FAILED(r) && step.empty()) step = std::string(what) + " (" + hr(r) + ")";
    };
    check(rule->put_Name(Bstr(name).b), "name");
    if (!e.get("description").empty()) check(rule->put_Description(Bstr(e.get("description")).b), "description");
    if (!program.empty()) check(rule->put_ApplicationName(Bstr(program).b), "program");
    check(rule->put_Protocol(protocol == "tcp" ? NET_FW_IP_PROTOCOL_TCP : protocol == "udp" ? NET_FW_IP_PROTOCOL_UDP : NET_FW_IP_PROTOCOL_ANY),
          "protocol");
    if (!port.empty()) check(rule->put_LocalPorts(Bstr(port).b), "port");
    if (!e.get("remoteAddresses").empty()) check(rule->put_RemoteAddresses(Bstr(e.get("remoteAddresses")).b), "remoteAddresses");
    check(rule->put_Direction(e.get("direction") == "out" ? NET_FW_RULE_DIR_OUT : NET_FW_RULE_DIR_IN), "direction");
    check(rule->put_Action(e.get("action") == "block" ? NET_FW_ACTION_BLOCK : NET_FW_ACTION_ALLOW), "action");
    long profiles = e.spec.hasObjectMember("profiles") ? long(e.spec["profiles"].getWithDefault<int64_t>(0x7FFFFFFF)) : 0x7FFFFFFF;
    check(rule->put_Profiles(profiles), "profiles");
    if (!e.get("group").empty()) check(rule->put_Grouping(Bstr(e.get("group")).b), "group");
    check(rule->put_Enabled(VARIANT_TRUE), "enabled");
    if (!step.empty()) {
        error = "invalid firewall rule setting: " + step;
        return false;
    }
    h = rules->Add(rule.p);
    if (FAILED(h)) {
        error = "cannot add the firewall rule (" + hr(h) + ")";
        return false;
    }
    log(install, "added firewall rule '" + name + "'");
    return true;
}

// =================================================================== scheduled tasks
std::string xmlEscape(const std::string& s) {
    std::string o;
    for (char c : s) {
        switch (c) {
        case '&': o += "&amp;"; break;
        case '<': o += "&lt;"; break;
        case '>': o += "&gt;"; break;
        case '"': o += "&quot;"; break;
        case '\'': o += "&apos;"; break;
        default: o += c;
        }
    }
    return o;
}

/// DOMAIN\name of a well-known SID or account name (empty if unknown).
std::string accountName(const std::string& sidOrName) {
    PSID sid = nullptr;
    std::vector<BYTE> buf;
    if (sidOrName.rfind("S-1-", 0) == 0) {
        ConvertStringSidToSidW(widen(sidOrName).c_str(), &sid);
    } else {
        DWORD sidLen = 0, domLen = 0;
        SID_NAME_USE use;
        LookupAccountNameW(nullptr, widen(sidOrName).c_str(), nullptr, &sidLen, nullptr, &domLen, &use);
        if (!sidLen) return {};
        buf.resize(sidLen);
        std::wstring dom(domLen, L'\0');
        if (!LookupAccountNameW(nullptr, widen(sidOrName).c_str(), buf.data(), &sidLen, dom.data(), &domLen, &use)) return {};
        sid = buf.data();
    }
    if (!sid) return {};
    wchar_t name[256], dom[256];
    DWORD n = 256, d = 256;
    SID_NAME_USE use;
    BOOL ok = LookupAccountSidW(nullptr, sid, name, &n, dom, &d, &use);
    if (sidOrName.rfind("S-1-", 0) == 0) LocalFree(sid);
    if (!ok) return {};
    return d ? narrow(dom) + "\\" + narrow(name) : narrow(name);
}

std::string taskXml(const Entry& e, const std::string& user) {
    std::string runAs = e.get("runAs");
    std::string x = "<?xml version=\"1.0\" encoding=\"UTF-16\"?>\n"
                    "<Task version=\"1.2\" xmlns=\"http://schemas.microsoft.com/windows/2004/02/mit/task\">\n"
                    "  <RegistrationInfo>\n";
    if (!e.get("description").empty()) x += "    <Description>" + xmlEscape(e.get("description")) + "</Description>\n";
    x += "  </RegistrationInfo>\n  <Triggers>\n";
    auto triggers = e.spec["triggers"];
    static const char* dayNames[] = {"monday", "tuesday", "wednesday", "thursday", "friday", "saturday", "sunday"};
    static const char* dayTags[] = {"Monday", "Tuesday", "Wednesday", "Thursday", "Friday", "Saturday", "Sunday"};
    for (uint32_t i = 0; i < triggers.size(); ++i) {
        auto t = triggers[i];
        std::string type(t["type"].getString());
        if (type == "daily" || type == "weekly") {
            x += "    <CalendarTrigger>\n";
            std::string repeat(t["repeat"].getString());
            if (!repeat.empty()) x += "      <Repetition><Interval>" + xmlEscape(repeat) + "</Interval></Repetition>\n";
            x += "      <StartBoundary>2000-01-01T" + std::string(t["at"].getString()) + ":00</StartBoundary>\n";
            if (type == "daily") {
                x += "      <ScheduleByDay><DaysInterval>" + std::to_string(t["every"].getWithDefault<int64_t>(1)) +
                     "</DaysInterval></ScheduleByDay>\n";
            } else {
                x += "      <ScheduleByWeek><DaysOfWeek>";
                auto days = t["days"];
                for (uint32_t k = 0; k < days.size(); ++k)
                    for (int d = 0; d < 7; ++d)
                        if (std::string(days[k].getString()) == dayNames[d]) x += std::string("<") + dayTags[d] + " />";
                x += "</DaysOfWeek><WeeksInterval>1</WeeksInterval></ScheduleByWeek>\n";
            }
            x += "    </CalendarTrigger>\n";
        } else {
            std::string tag = type == "logon" ? "LogonTrigger" : "BootTrigger";
            x += "    <" + tag + ">\n";
            std::string delay(t["delay"].getString());
            if (!delay.empty()) x += "      <Delay>" + xmlEscape(delay) + "</Delay>\n";
            if (type == "logon" && runAs == "installingUser") x += "      <UserId>" + xmlEscape(user) + "</UserId>\n";
            x += "    </" + tag + ">\n";
        }
    }
    x += "  </Triggers>\n  <Principals>\n    <Principal id=\"Author\">\n";
    if (runAs == "users") x += "      <GroupId>S-1-5-32-545</GroupId>\n";
    else if (runAs == "installingUser") x += "      <UserId>" + xmlEscape(user) + "</UserId>\n      <LogonType>InteractiveToken</LogonType>\n";
    else x += std::string("      <UserId>") + (runAs == "localService" ? "S-1-5-19" : runAs == "networkService" ? "S-1-5-20" : "S-1-5-18") + "</UserId>\n";
    x += std::string("      <RunLevel>") + (e.flag("highest") ? "HighestAvailable" : "LeastPrivilege") + "</RunLevel>\n";
    x += "    </Principal>\n  </Principals>\n  <Settings>\n"
         "    <MultipleInstancesPolicy>IgnoreNew</MultipleInstancesPolicy>\n";
    bool battery = e.flag("runOnBattery");
    x += std::string("    <DisallowStartIfOnBatteries>") + (battery ? "false" : "true") + "</DisallowStartIfOnBatteries>\n";
    x += std::string("    <StopIfGoingOnBatteries>") + (battery ? "false" : "true") + "</StopIfGoingOnBatteries>\n";
    x += std::string("    <StartWhenAvailable>") + (e.flag("startWhenAvailable") ? "true" : "false") + "</StartWhenAvailable>\n";
    x += std::string("    <Enabled>") + (e.flag("enabled") ? "true" : "false") + "</Enabled>\n";
    x += std::string("    <Hidden>") + (e.flag("hidden") ? "true" : "false") + "</Hidden>\n";
    std::string limit = e.get("timeLimit");
    x += "    <ExecutionTimeLimit>" + (limit.empty() ? std::string("PT0S") : xmlEscape(limit)) + "</ExecutionTimeLimit>\n";
    x += "  </Settings>\n  <Actions Context=\"Author\">\n    <Exec>\n";
    x += "      <Command>" + xmlEscape(e.get("program")) + "</Command>\n";
    if (!e.get("arguments").empty()) x += "      <Arguments>" + xmlEscape(e.get("arguments")) + "</Arguments>\n";
    if (!e.get("workingDirectory").empty()) x += "      <WorkingDirectory>" + xmlEscape(e.get("workingDirectory")) + "</WorkingDirectory>\n";
    x += "    </Exec>\n  </Actions>\n</Task>\n";
    return x;
}

/// "\A\B" -> {"A", "B"}.
std::vector<std::string> folderParts(const std::string& folder) {
    std::vector<std::string> parts;
    std::string cur;
    for (char c : folder) {
        if (c == '\\' || c == '/') {
            if (!cur.empty()) parts.push_back(cur);
            cur.clear();
        } else cur += c;
    }
    if (!cur.empty()) parts.push_back(cur);
    return parts;
}

bool scheduledTask(MSIHANDLE install, const Entry& e, bool add, std::string& error) {
    ComInit com;
    Com<ITaskService> svc;
    HRESULT h = CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskService),
                                 reinterpret_cast<void**>(svc.put()));
    VARIANT empty;
    VariantInit(&empty);
    if (SUCCEEDED(h)) h = svc->Connect(empty, empty, empty, empty);
    Com<ITaskFolder> root;
    if (SUCCEEDED(h)) h = svc->GetFolder(Bstr("\\").b, root.put());
    if (FAILED(h)) {
        error = "cannot connect to the Task Scheduler (" + hr(h) + ")";
        return false;
    }
    std::string name = e.get("name");
    auto parts = folderParts(e.get("folder"));
    // One name in the folder (no path), "." and ".." are no folder names, and \Microsoft holds the
    // tasks of Windows.
    if (name.empty() || name.find_first_of("\\/") != std::string::npos || name == "." || name == "..") {
        error = "'" + name + "' is not a task name";
        return false;
    }
    for (auto& part : parts)
        if (part == "." || part == "..") {
            error = "the task folder '" + e.get("folder") + "' contains '" + part + "'";
            return false;
        }
    if (!parts.empty() && _stricmp(parts[0].c_str(), "Microsoft") == 0) {
        error = "the task folder '" + e.get("folder") + "' is under \\Microsoft, which holds the tasks of Windows";
        return false;
    }
    if (add && e.get("program").empty()) {
        error = "`program` resolved to an empty value";
        return false;
    }
    // Open (or create) the folder, level by level.
    std::vector<Com<ITaskFolder>> chain(parts.size() + 1);
    root.p->AddRef();
    chain[0].p = root.p;
    std::string path;
    for (size_t i = 0; i < parts.size(); ++i) {
        path += "\\" + parts[i];
        if (FAILED(svc->GetFolder(Bstr(path).b, chain[i + 1].put()))) {
            if (!add) return true;  // nothing to delete
            h = chain[i]->CreateFolder(Bstr(parts[i]).b, empty, chain[i + 1].put());
            if (FAILED(h)) {
                error = "cannot create the task folder " + path + " (" + hr(h) + ")";
                return false;
            }
        }
    }
    ITaskFolder* folder = chain.back().p;
    std::string full = path + "\\" + name;
    if (!add) {
        h = folder->DeleteTask(Bstr(name).b, 0);
        if (SUCCEEDED(h)) log(install, "deleted scheduled task " + full);
        // Remove the folders that are now empty (not the root).
        for (size_t i = parts.size(); i > 0; --i) {
            Com<IRegisteredTaskCollection> tasks;
            Com<ITaskFolderCollection> folders;
            LONG nt = 1, nf = 1;
            if (SUCCEEDED(chain[i]->GetTasks(TASK_ENUM_HIDDEN, tasks.put()))) tasks->get_Count(&nt);
            if (SUCCEEDED(chain[i]->GetFolders(0, folders.put()))) folders->get_Count(&nf);
            if (nt != 0 || nf != 0) break;
            if (FAILED(chain[i - 1]->DeleteFolder(Bstr(parts[i - 1]).b, 0))) break;
        }
        return true;
    }
    std::string runAs = e.get("runAs");
    std::string user;
    TASK_LOGON_TYPE logon = TASK_LOGON_SERVICE_ACCOUNT;
    if (runAs == "installingUser") {
        user = accountName(e.get("user"));
        if (user.empty()) {
            error = "cannot find the account of the installing user '" + e.get("user") + "'";
            return false;
        }
        logon = TASK_LOGON_INTERACTIVE_TOKEN;
    } else if (runAs == "users") {
        user = accountName("S-1-5-32-545");
        logon = TASK_LOGON_GROUP;
    } else {
        user = accountName(runAs == "localService" ? "S-1-5-19" : runAs == "networkService" ? "S-1-5-20" : "S-1-5-18");
    }
    std::string xml = taskXml(e, user);
    VARIANT account;
    VariantInit(&account);
    account.vt = VT_BSTR;
    account.bstrVal = SysAllocString(widen(user).c_str());
    Com<IRegisteredTask> task;
    h = folder->RegisterTask(Bstr(name).b, Bstr(xml).b, TASK_CREATE_OR_UPDATE, account, empty, logon, empty, task.put());
    VariantClear(&account);
    if (FAILED(h)) {
        error = "cannot register the scheduled task " + full + " (" + hr(h) + ")";
        return false;
    }
    log(install, "registered scheduled task " + full + " (runs as " + user + ")");
    return true;
}

// =================================================================== configuration edits
struct Records {
    HKEY key = nullptr;
    explicit Records(const std::string& upgradeCode) {
        std::wstring path = L"Software\\Kompou\\ConfigEdits\\" + widen(upgradeCode);
        bool system = runningAsSystem();
        HKEY root = system ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
        RegCreateKeyExW(root, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY | (system ? WRITE_DAC : 0), nullptr,
                        &key, nullptr);
        // HKLM\Software is readable by every user, the copies of the edited files need not be: only
        // SYSTEM and Administrators (also for keys that an older host made).
        if (key && system) {
            PSECURITY_DESCRIPTOR sd = nullptr;
            if (ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;KA;;;SY)(A;OICI;KA;;;BA)", SDDL_REVISION_1, &sd, nullptr)) {
                PACL dacl = nullptr;
                BOOL present = FALSE, defaulted = FALSE;
                if (GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) && present)
                    SetSecurityInfo(key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr, dacl,
                                    nullptr);
                LocalFree(sd);
            }
        }
    }
    Records(const Records&) = delete;
    Records& operator=(const Records&) = delete;
    ~Records() { if (key) RegCloseKey(key); }

    /// The data of value `name` if it has type `type`.
    bool read(const std::string& name, DWORD type, std::string& out) {
        if (!key) return false;
        auto w = widen(name);
        DWORD size = 0, actual = 0;
        LSTATUS rc = RegQueryValueExW(key, w.c_str(), nullptr, &actual, nullptr, &size);
        // The size can change between the two calls: try again while it grows.
        for (int tries = 0; rc == ERROR_SUCCESS && tries < 4; ++tries) {
            out.assign(size, '\0');
            DWORD got = size;
            rc = RegQueryValueExW(key, w.c_str(), nullptr, &actual, reinterpret_cast<BYTE*>(out.data()), &got);
            if (rc == ERROR_SUCCESS) {
                out.resize(got);
                return actual == type;
            }
            if (rc == ERROR_MORE_DATA) {
                size = got;
                rc = ERROR_SUCCESS;
            }
        }
        return false;
    }
    std::string get(const std::string& name) {
        std::string bytes;
        if (!read(name, REG_SZ, bytes)) return {};
        std::wstring w(reinterpret_cast<const wchar_t*>(bytes.data()), bytes.size() / sizeof(wchar_t));
        return narrow(w.c_str());
    }
    void set(const std::string& name, const std::string& value) {
        if (!key) return;
        auto w = widen(value);
        RegSetValueExW(key, widen(name).c_str(), 0, REG_SZ, reinterpret_cast<const BYTE*>(w.c_str()), DWORD((w.size() + 1) * sizeof(wchar_t)));
    }
    bool getBinary(const std::string& name, std::string& out) { return read(name, REG_BINARY, out); }
    bool setBinary(const std::string& name, const std::string& data) {
        return key && RegSetValueExW(key, widen(name).c_str(), 0, REG_BINARY, reinterpret_cast<const BYTE*>(data.data()), DWORD(data.size())) ==
                          ERROR_SUCCESS;
    }
    void remove(const std::string& name) {
        if (key) RegDeleteValueW(key, widen(name).c_str());
    }
    std::vector<std::string> names() {
        std::vector<std::string> out;
        for (DWORD i = 0; key; ++i) {
            wchar_t name[16384];
            DWORD n = DWORD(std::size(name));
            if (RegEnumValueW(key, i, name, &n, nullptr, nullptr, nullptr, nullptr) != ERROR_SUCCESS) break;
            out.push_back(narrow(std::wstring(name, n).c_str()));
        }
        return out;
    }
};

/// Deletes the key of a product when it holds no more records (and its parents when empty).
void pruneRecords(const std::string& upgradeCode) {
    HKEY root = runningAsSystem() ? HKEY_LOCAL_MACHINE : HKEY_CURRENT_USER;
    for (std::wstring k : {L"Software\\Kompou\\ConfigEdits\\" + widen(upgradeCode), std::wstring(L"Software\\Kompou\\ConfigEdits"),
                           std::wstring(L"Software\\Kompou")}) {
        // RegDeleteKeyEx deletes a key that still has values: look first.
        HKEY h = nullptr;
        if (RegOpenKeyExW(root, k.c_str(), 0, KEY_READ | KEY_WOW64_64KEY, &h) != ERROR_SUCCESS) break;
        DWORD subkeys = 1, values = 1;
        RegQueryInfoKeyW(h, nullptr, nullptr, nullptr, &subkeys, nullptr, nullptr, &values, nullptr, nullptr, nullptr, nullptr);
        RegCloseKey(h);
        if (subkeys || values || RegDeleteKeyExW(root, k.c_str(), KEY_WOW64_64KEY, 0) != ERROR_SUCCESS) break;
    }
}

// The copy of an edited file lives in the records (the registry), not next to the file: a copy in
// the file's folder is a file that a user may be able to plant or replace, and LocalSystem would
// copy it over the edited file on rollback.
constexpr size_t kMaxCopy = 4 * 1024 * 1024;

/// Keeps the content of `file` as "<id>.copy" in the records. A missing file has no copy.
bool backup(Records& rec, const std::string& id, const std::wstring& file, std::string& error) {
    rec.remove(id + ".copy");
    HANDLE h = CreateFileW(file.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    if (h == INVALID_HANDLE_VALUE) {
        DWORD e = GetLastError();
        if (e == ERROR_FILE_NOT_FOUND || e == ERROR_PATH_NOT_FOUND) return true;
        error = "cannot read the file for its backup (error " + std::to_string(e) + ")";
        return false;
    }
    LARGE_INTEGER size{};
    std::string data;
    bool ok = GetFileSizeEx(h, &size) != FALSE;
    if (ok && size.QuadPart > LONGLONG(kMaxCopy)) {
        CloseHandle(h);
        error = "the file is larger than 4 MB, too large to back up for a rollback";
        return false;
    }
    if (ok) {
        data.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = data.empty() || (ReadFile(h, data.data(), DWORD(data.size()), &got, nullptr) && got == data.size());
    }
    CloseHandle(h);
    if (!ok || !rec.setBinary(id + ".copy", data)) {
        error = "cannot back up the file (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
}

/// Writes "<id>.copy" back into `file` (which must still exist) and forgets the copy.
void restoreBackup(MSIHANDLE install, Records& rec, const std::string& id, const std::wstring& file) {
    std::string data;
    if (!rec.getBinary(id + ".copy", data)) return;
    rec.remove(id + ".copy");
    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, TRUNCATE_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
    DWORD written = 0;
    bool ok = h != INVALID_HANDLE_VALUE && (data.empty() || (WriteFile(h, data.data(), DWORD(data.size()), &written, nullptr) && written == data.size()));
    DWORD error = GetLastError();
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
    if (ok) log(install, "restored " + narrow(file));
    else log(install, "could not restore " + narrow(file) + " from its backup (error " + std::to_string(error) + ")");
}

ConfigEdit configEdit(const Entry& e, const std::string& file) {
    ConfigEdit c;
    c.format = e.get("format");
    // "auto": the file is a [#reference]; its name is known now.
    if (c.format == "auto") {
        std::string ext = file.size() >= 5 ? file.substr(file.size() - 5) : std::string();
        for (auto& ch : ext) ch = char(tolower((unsigned char)ch));
        c.format = ext == ".json" ? "json" : "xml";
    }
    c.path = e.get("path");
    c.action = e.get("action");
    c.value = e.get("value");
    c.type = e.get("type");
    if (e.spec.hasObjectMember("namespaces")) {
        auto ns = e.spec["namespaces"];
        for (uint32_t i = 0; i < ns.size(); ++i) {
            auto m = ns.getObjectMemberAt(i);
            c.namespaces.emplace_back(m.name, std::string(m.value.getString()));
        }
    }
    return c;
}

/// Runs the configuration edit `e` in direction `op` (install/remove), or its rollback.
bool configEditAction(MSIHANDLE install, const Entry& e, const std::string& op, bool rollback, bool rollbackEnabled,
                      const std::string& upgradeCode, std::string& error) {
    std::string file = e.get("file");
    std::wstring path = widen(file);
    // As LocalSystem only files that a user cannot redirect: the folders and the file belong to the
    // administrators, and no link leads elsewhere (checkFileForSystem).
    if (runningAsSystem()) {
        std::wstring full;
        if (!checkFileForSystem(path, full, error)) {
            error = "the file " + file + " " + error + "; per-machine installations only edit files that only administrators can change";
            return false;
        }
        path = full;
    }
    auto edit = configEdit(e, file);
    Records rec(upgradeCode);
    std::string original = rec.get(e.id), state = rec.get(e.id + ".state");
    if (op == "install" && !rollback) {
        if (GetFileAttributesW(path.c_str()) == INVALID_FILE_ATTRIBUTES) {
            error = "the file " + file + " does not exist";
            return false;
        }
        if (rollbackEnabled && !backup(rec, e.id, path, error)) {
            error = file + ": " + error;
            return false;
        }
        ConfigOriginal o;
        // Keep the first original (a repair or an upgrade edits the file again).
        if (!applyConfigEdit(path, edit, original.empty() ? &o : nullptr, error)) {
            error = file + ": " + error;
            return false;
        }
        if (original.empty()) {
            rec.set(e.id, o.toJson());
            rec.set(e.id + ".state", rollbackEnabled ? "pending" : "done");
        }
        log(install, "edited " + file + " (" + edit.action + " " + edit.path + ")");
        return true;
    }
    if (op == "install" && rollback) {
        restoreBackup(install, rec, e.id, path);
        if (state == "pending") {
            rec.remove(e.id);
            rec.remove(e.id + ".state");
        }
        return true;
    }
    if (op == "remove" && !rollback) {
        ConfigOriginal o;
        if (original.empty() || !ConfigOriginal::fromJson(original, o)) return true;  // never applied
        std::string why;
        if (rollbackEnabled && !backup(rec, e.id, path, why)) log(install, "no backup of " + file + " for a rollback: " + why);
        if (!restoreConfigEdit(path, edit, o, why))
            log(install, "could not undo the edit of " + file + ": " + why);  // an uninstall goes on
        else
            log(install, "undid the edit of " + file + " (" + edit.path + ")");
        if (rollbackEnabled) rec.set(e.id + ".state", "removing");
        else {
            rec.remove(e.id);
            rec.remove(e.id + ".state");
            pruneRecords(upgradeCode);
        }
        return true;
    }
    // remove, rollback
    restoreBackup(install, rec, e.id, path);
    if (state == "removing") rec.set(e.id + ".state", "done");
    return true;
}

/// The installation succeeded: deletes the copies of the edited files and settles the records.
UINT commit(MSIHANDLE, const std::vector<std::string>& data) {
    {
        Records rec(data[3]);
        auto ends = [](const std::string& s, const std::string& tail) {
            return s.size() > tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
        };
        for (auto& name : rec.names()) {
            if (ends(name, ".copy")) {
                rec.remove(name);
            } else if (ends(name, ".state")) {
                std::string id = name.substr(0, name.size() - 6), state = rec.get(name);
                if (state == "pending") rec.set(name, "done");
                else if (state == "removing") {
                    rec.remove(id);
                    rec.remove(name);
                }
            }
        }
    }
    pruneRecords(data[3]);
    return ERROR_SUCCESS;
}

// =================================================================== closing programs
struct Match {
    std::wstring target;
    bool fullPath;
};

std::vector<DWORD> processesOf(const Match& m) {
    std::vector<DWORD> pids;
    HANDLE snap = CreateToolhelp32Snapshot(TH32CS_SNAPPROCESS, 0);
    if (snap == INVALID_HANDLE_VALUE) return pids;
    PROCESSENTRY32W pe{sizeof(pe)};
    for (BOOL ok = Process32FirstW(snap, &pe); ok; ok = Process32NextW(snap, &pe)) {
        if (pe.th32ProcessID == GetCurrentProcessId() || pe.th32ProcessID == 0) continue;
        if (!m.fullPath) {
            if (_wcsicmp(pe.szExeFile, m.target.c_str()) == 0) pids.push_back(pe.th32ProcessID);
            continue;
        }
        // Compare the full path only for processes of that file name.
        const wchar_t* slash = wcsrchr(m.target.c_str(), L'\\');
        if (!slash || _wcsicmp(pe.szExeFile, slash + 1) != 0) continue;
        HANDLE p = OpenProcess(PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pe.th32ProcessID);
        if (!p) continue;
        wchar_t path[MAX_PATH * 2];
        DWORD n = DWORD(std::size(path));
        if (QueryFullProcessImageNameW(p, 0, path, &n) && _wcsicmp(path, m.target.c_str()) == 0) pids.push_back(pe.th32ProcessID);
        CloseHandle(p);
    }
    CloseHandle(snap);
    return pids;
}

BOOL CALLBACK closeWindows(HWND h, LPARAM l) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid == DWORD(l) && IsWindowVisible(h) && !GetWindow(h, GW_OWNER)) PostMessageW(h, WM_CLOSE, 0, 0);
    return TRUE;
}

void closeApplication(MSIHANDLE install, const Entry& e) {
    std::string condition = e.get("condition");
    if (!condition.empty() && MsiEvaluateConditionW(install, widen(condition).c_str()) != MSICONDITION_TRUE) return;
    std::string target = formatText(install, e.get("target"));
    if (target.empty()) return;
    Match m{widen(target), target.find('\\') != std::string::npos};
    auto pids = processesOf(m);
    if (pids.empty()) return;
    log(install, "closing " + target + " (" + std::to_string(pids.size()) + " process(es))");
    std::vector<HANDLE> handles;
    for (DWORD pid : pids) {
        if (HANDLE p = OpenProcess(SYNCHRONIZE | PROCESS_TERMINATE | PROCESS_QUERY_LIMITED_INFORMATION, FALSE, pid)) handles.push_back(p);
        EnumWindows(closeWindows, LPARAM(pid));
    }
    int64_t seconds = e.spec.hasObjectMember("timeout") ? e.spec["timeout"].getWithDefault<int64_t>(10) : 10;
    DWORD deadline = GetTickCount() + DWORD(std::max<int64_t>(0, seconds) * 1000);
    for (HANDLE p : handles) {
        DWORD now = GetTickCount();
        DWORD wait = int(deadline - now) > 0 ? deadline - now : 0;
        if (WaitForSingleObject(p, wait) == WAIT_TIMEOUT) {
            if (e.flag("terminate")) {
                TerminateProcess(p, 1);
                WaitForSingleObject(p, 5000);
                log(install, "ended " + target + " (it did not close within " + std::to_string(seconds) + " s)");
            } else {
                log(install, target + " is still running (it did not close within " + std::to_string(seconds) + " s)");
            }
        }
        CloseHandle(p);
    }
}

} // namespace

extern "C" UINT __stdcall RunNative(MSIHANDLE install) {
    bool rollback = MsiGetMode(install, MSIRUNMODE_ROLLBACK) != FALSE;
    auto data = splitData(getProperty(install, "CustomActionData"));
    if (data.size() < 4) {
        log(install, "invalid CustomActionData for a native action");
        return rollback ? ERROR_SUCCESS : ERROR_INSTALL_FAILURE;
    }
    if (data[0] == "commit") return commit(install, data);
    Entry e;
    if (!entryFor(install, data, e)) return rollback ? ERROR_SUCCESS : ERROR_INSTALL_FAILURE;
    const std::string& op = data[1];
    if (op != "install" && op != "remove") {
        log(install, "[" + e.id + "] unknown direction '" + op + "'");
        return rollback ? ERROR_SUCCESS : ERROR_INSTALL_FAILURE;
    }
    bool rollbackEnabled = data[2] != "1";
    // install adds, remove deletes; a rollback does the opposite.
    bool add = (op == "install") != rollback;
    std::string error;
    bool ok = true;
    if (e.kind == "firewall") ok = firewall(install, e, add, error);
    else if (e.kind == "scheduledTask") ok = scheduledTask(install, e, add, error);
    else if (e.kind == "configEdit") {
        ok = configEditAction(install, e, op, rollback, rollbackEnabled, data[3], error);
        pruneRecords(data[3]);  // e.g. after a rollback, or an edit that failed
    }
    else {
        error = "unknown native action kind '" + e.kind + "'";
        ok = false;
    }
    if (ok) return ERROR_SUCCESS;
    log(install, "[" + e.id + "] " + error);
    // A failed rollback step must not stop the rest of the rollback; an uninstall goes on too.
    return rollback || op == "remove" ? ERROR_SUCCESS : ERROR_INSTALL_FAILURE;
}

extern "C" UINT __stdcall CloseApplications(MSIHANDLE install) {
    choc::value::Value all;
    if (!loadEntries(install, all)) return ERROR_SUCCESS;
    auto entries = all["entries"];
    for (uint32_t i = 0; i < entries.size(); ++i) {
        auto m = entries.getObjectMemberAt(i);
        if (std::string(m.value["kind"].getString()) != "closeApplication") continue;
        Entry e;
        e.id = m.name;
        e.kind = "closeApplication";
        e.spec = choc::value::Value(m.value["spec"]);
        closeApplication(install, e);
    }
    return ERROR_SUCCESS;
}
