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
// Rollback: an action run in rollback mode puts back what its direction replaced. Right before a
// firewall rule or a task is changed, what is there under its name (or that nothing is) is kept as
// "<id>.kept-install" or "<id>.kept-remove" (REG_BINARY, JSON) in the records below; the rollback
// restores exactly that, and does nothing when nothing was kept, because then nothing was changed.
// For a configuration edit, the same record holds what the records said about it before, and
// "<id>.copy-install" or "<id>.copy-remove" the content of the file. The direction is in the names
// because an upgrade can remove the old version's entry and install the new one's, with the same id,
// in one transaction: its rollback needs both. Configuration edits
// keep what they replaced under Software\Kompou\ConfigEdits\<UpgradeCode> (HKLM for per-machine
// installations, readable by SYSTEM and Administrators only; HKCU for per-user ones) to put it back
// on uninstall; "<id>.state" tells whether the running installation has yet to commit the edit
// ("pending") or its removal ("removing"). The commit action deletes everything that was kept for a
// rollback. ("<id>.copy" is the copy of CA hosts before 1.3.5, and "<id>.backup", the name of a file
// "<file>.kompou-backup" next to the edited file, is what CA hosts before protocol 4 wrote; the old
// version's own host uses the first during an upgrade.)
//
// As LocalSystem, configuration edits only touch files that a user cannot redirect
// (ConfigFile in ConfigEdit.cpp keeps the checked file open until the edit is done); firewall rules and scheduled tasks refuse settings that
// resolved to nothing where the definition gave a value, and names that would replace what Windows
// owns (firewall rules of Windows, tasks under \Microsoft). A task, and every folder it is in, must
// belong to the administrators: the owner of a task that is there already, or of its folder, stays
// the owner when the task is registered again, and could change what then runs as LocalSystem.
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
#include <functional>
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

// =================================================================== records
struct Records {
    HKEY key = nullptr;
    explicit Records(const std::string& upgradeCode) {
        std::wstring path = L"Software\\Kompou\\ConfigEdits\\" + widen(upgradeCode);
        bool system = runningAsSystem();
        if (system) {
            openProtected(path);
            return;
        }
        if (RegCreateKeyExW(HKEY_CURRENT_USER, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY, nullptr, &key, nullptr) !=
            ERROR_SUCCESS)
            key = nullptr;
    }
    /// The key in HKLM. HKLM\Software is readable by every user, the copies of the edited files need not
    /// be: only SYSTEM and Administrators. The key is made with these rights, so that no user can open
    /// it before they are set (an open key stays readable). Without them there is no key, and an edit
    /// that needs a copy for the rollback fails.
    void openProtected(const std::wstring& path) {
        PSECURITY_DESCRIPTOR sd = nullptr;
        PACL dacl = nullptr;
        BOOL present = FALSE, defaulted = FALSE;
        if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(L"D:P(A;OICI;KA;;;SY)(A;OICI;KA;;;BA)", SDDL_REVISION_1, &sd, nullptr)) return;
        if (GetSecurityDescriptorDacl(sd, &present, &dacl, &defaulted) && present && dacl) {
            // The keys above it hold nothing secret, and may be a product's own: with the usual rights.
            HKEY parent = nullptr;
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.substr(0, path.rfind(L'\\')).c_str(), 0, nullptr, 0, KEY_CREATE_SUB_KEY | KEY_WOW64_64KEY,
                                nullptr, &parent, nullptr) == ERROR_SUCCESS)
                RegCloseKey(parent);
            SECURITY_ATTRIBUTES sa{sizeof sa, sd, FALSE};
            if (RegCreateKeyExW(HKEY_LOCAL_MACHINE, path.c_str(), 0, nullptr, 0, KEY_READ | KEY_WRITE | KEY_WOW64_64KEY | WRITE_DAC, &sa, &key,
                                nullptr) != ERROR_SUCCESS) {
                key = nullptr;
            } else if (SetSecurityInfo(key, SE_REGISTRY_KEY, DACL_SECURITY_INFORMATION | PROTECTED_DACL_SECURITY_INFORMATION, nullptr, nullptr,
                                       dacl, nullptr) != ERROR_SUCCESS) {  // a key that was there, of an older host
                RegCloseKey(key);
                key = nullptr;
            }
        }
        LocalFree(sd);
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

/// The record with what rule or task `id` replaced in direction `op` (install/remove).
std::string keptName(const std::string& id, const std::string& op) { return id + ".kept-" + op; }

/// Keeps `text`, what is there before a rule or a task changes, for the rollback.
using Keep = std::function<bool(const choc::value::Value& before, std::string& error)>;

std::string textOf(BSTR b) { return b ? narrow(std::wstring(b, SysStringLen(b)).c_str()) : std::string(); }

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

bool openRules(Com<INetFwRules>& rules, std::string& error) {
    Com<INetFwPolicy2> policy;
    HRESULT h = CoCreateInstance(__uuidof(NetFwPolicy2), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwPolicy2),
                                 reinterpret_cast<void**>(policy.put()));
    if (SUCCEEDED(h)) h = policy->get_Rules(rules.put());
    if (FAILED(h)) error = "cannot open the Windows Firewall settings (" + hr(h) + ")";
    return SUCCEEDED(h);
}

// The settings of a rule by the name they have in its copy. The order is the one to set them in: the ports and ICMP types
// depend on the protocol.
struct RuleText { const char* name; HRESULT (STDMETHODCALLTYPE INetFwRule::*get)(BSTR*); HRESULT (STDMETHODCALLTYPE INetFwRule::*put)(BSTR); };
const RuleText kRuleTexts[] = {
    {"name", &INetFwRule::get_Name, &INetFwRule::put_Name},
    {"description", &INetFwRule::get_Description, &INetFwRule::put_Description},
    {"program", &INetFwRule::get_ApplicationName, &INetFwRule::put_ApplicationName},
    {"service", &INetFwRule::get_ServiceName, &INetFwRule::put_ServiceName},
    {"localPorts", &INetFwRule::get_LocalPorts, &INetFwRule::put_LocalPorts},
    {"remotePorts", &INetFwRule::get_RemotePorts, &INetFwRule::put_RemotePorts},
    {"localAddresses", &INetFwRule::get_LocalAddresses, &INetFwRule::put_LocalAddresses},
    {"remoteAddresses", &INetFwRule::get_RemoteAddresses, &INetFwRule::put_RemoteAddresses},
    {"icmp", &INetFwRule::get_IcmpTypesAndCodes, &INetFwRule::put_IcmpTypesAndCodes},
    {"interfaceTypes", &INetFwRule::get_InterfaceTypes, &INetFwRule::put_InterfaceTypes},
    {"group", &INetFwRule::get_Grouping, &INetFwRule::put_Grouping},
};
struct RuleText3 { const char* name; HRESULT (STDMETHODCALLTYPE INetFwRule3::*get)(BSTR*); HRESULT (STDMETHODCALLTYPE INetFwRule3::*put)(BSTR); };
const RuleText3 kRuleTexts3[] = {
    {"package", &INetFwRule3::get_LocalAppPackageId, &INetFwRule3::put_LocalAppPackageId},
    {"owner", &INetFwRule3::get_LocalUserOwner, &INetFwRule3::put_LocalUserOwner},
    {"localUsers", &INetFwRule3::get_LocalUserAuthorizedList, &INetFwRule3::put_LocalUserAuthorizedList},
    {"remoteUsers", &INetFwRule3::get_RemoteUserAuthorizedList, &INetFwRule3::put_RemoteUserAuthorizedList},
    {"remoteComputers", &INetFwRule3::get_RemoteMachineAuthorizedList, &INetFwRule3::put_RemoteMachineAuthorizedList},
};

/// A copy of `r` from which addRuleCopy makes the same rule. A rule for some network interfaces only is refused: losing
/// that limit would widen it.
bool copyRule(INetFwRule* r, choc::value::Value& out, std::string& error) {
    out = choc::value::createObject("rule");
    auto check = [&](HRESULT h, const char* what) {
        if (FAILED(h) && error.empty()) error = std::string("cannot read `") + what + "` of the firewall rule that is there (" + hr(h) + ")";
        return SUCCEEDED(h);
    };
    auto text = [&](const char* name, HRESULT h, BSTR b) {
        if (check(h, name)) {
            auto t = textOf(b);
            if (!t.empty()) out.addMember(name, t);
        }
        SysFreeString(b);
    };
    for (auto& t : kRuleTexts) {
        BSTR b = nullptr;
        HRESULT h = (r->*t.get)(&b);
        text(t.name, h, b);
    }
    long protocol = 0, profiles = 0;
    NET_FW_RULE_DIRECTION direction = NET_FW_RULE_DIR_IN;
    NET_FW_ACTION action = NET_FW_ACTION_BLOCK;
    VARIANT_BOOL enabled = VARIANT_FALSE, edge = VARIANT_FALSE;
    if (check(r->get_Protocol(&protocol), "protocol")) out.addMember("protocol", int64_t(protocol));
    if (check(r->get_Profiles(&profiles), "profiles")) out.addMember("profiles", int64_t(profiles));
    if (check(r->get_Direction(&direction), "direction")) out.addMember("direction", int64_t(direction));
    if (check(r->get_Action(&action), "action")) out.addMember("action", int64_t(action));
    if (check(r->get_Enabled(&enabled), "enabled")) out.addMember("enabled", enabled != VARIANT_FALSE);
    if (check(r->get_EdgeTraversal(&edge), "edgeTraversal")) out.addMember("edge", int64_t(edge != VARIANT_FALSE));
    VARIANT interfaces;
    VariantInit(&interfaces);
    if (check(r->get_Interfaces(&interfaces), "interfaces") && interfaces.vt != VT_EMPTY && interfaces.vt != VT_NULL && error.empty())
        error = "the firewall rule that is there is for some network interfaces only";
    VariantClear(&interfaces);
    Com<INetFwRule3> r3;
    if (SUCCEEDED(r->QueryInterface(__uuidof(INetFwRule3), reinterpret_cast<void**>(r3.put())))) {
        for (auto& t : kRuleTexts3) {
            BSTR b = nullptr;
            HRESULT h = (r3.p->*t.get)(&b);
            text(t.name, h, b);
        }
        long secure = 0, options = 0;
        if (check(r3->get_SecureFlags(&secure), "secureFlags")) out.addMember("secure", int64_t(secure));
        if (check(r3->get_EdgeTraversalOptions(&options), "edgeTraversalOptions")) out.setMember("edge", int64_t(options));
    }
    return error.empty();
}

bool addRuleCopy(INetFwRules* rules, const choc::value::ValueView& copy, std::string& error) {
    Com<INetFwRule> r;
    HRESULT h = CoCreateInstance(__uuidof(NetFwRule), nullptr, CLSCTX_INPROC_SERVER, __uuidof(INetFwRule), reinterpret_cast<void**>(r.put()));
    auto check = [&](HRESULT x, const char* what) {
        if (FAILED(x) && error.empty()) error = std::string(what) + " (" + hr(x) + ")";
    };
    check(h, "cannot create a firewall rule");
    if (FAILED(h)) return false;
    auto number = [&](const char* name) { return long(copy[name].getWithDefault<int64_t>(0)); };
    check(r->put_Protocol(number("protocol")), "protocol");
    check(r->put_Direction(NET_FW_RULE_DIRECTION(number("direction"))), "direction");
    for (auto& t : kRuleTexts)
        if (copy.hasObjectMember(t.name)) check((r.p->*t.put)(Bstr(std::string(copy[t.name].getString())).b), t.name);
    check(r->put_Action(NET_FW_ACTION(number("action"))), "action");
    check(r->put_Profiles(number("profiles")), "profiles");
    check(r->put_Enabled(copy["enabled"].getWithDefault<bool>(false) ? VARIANT_TRUE : VARIANT_FALSE), "enabled");
    Com<INetFwRule3> r3;
    if (SUCCEEDED(r->QueryInterface(__uuidof(INetFwRule3), reinterpret_cast<void**>(r3.put())))) {
        for (auto& t : kRuleTexts3)
            if (copy.hasObjectMember(t.name)) check((r3.p->*t.put)(Bstr(std::string(copy[t.name].getString())).b), t.name);
        if (number("secure")) check(r3->put_SecureFlags(number("secure")), "secureFlags");
        if (number("edge")) check(r3->put_EdgeTraversalOptions(number("edge")), "edgeTraversalOptions");
    } else if (number("edge")) {
        check(r->put_EdgeTraversal(VARIANT_TRUE), "edgeTraversal");
    }
    if (!error.empty()) return false;  // never a rule that is wider than the one that was there
    check(rules->Add(r.p), "cannot add the firewall rule");
    return error.empty();
}

/// Copies of every rule named `name` (an array, empty when there is none).
bool copyRules(INetFwRules* rules, const std::string& name, choc::value::Value& out, std::string& error) {
    out = choc::value::createEmptyArray();
    Com<INetFwRule> first;
    if (FAILED(rules->Item(Bstr(name).b, first.put()))) return true;
    Com<IUnknown> unknown;
    Com<IEnumVARIANT> all;
    HRESULT h = rules->get__NewEnum(unknown.put());
    if (SUCCEEDED(h)) h = unknown->QueryInterface(__uuidof(IEnumVARIANT), reinterpret_cast<void**>(all.put()));
    if (FAILED(h)) {
        error = "cannot list the firewall rules (" + hr(h) + ")";
        return false;
    }
    auto wanted = widen(name);
    for (;;) {
        VARIANT v;
        VariantInit(&v);
        ULONG got = 0;
        if (all->Next(1, &v, &got) != S_OK || got == 0) break;
        Com<INetFwRule> r;
        if (v.vt == VT_DISPATCH && v.pdispVal) v.pdispVal->QueryInterface(__uuidof(INetFwRule), reinterpret_cast<void**>(r.put()));
        VariantClear(&v);
        BSTR b = nullptr;
        if (!r.p || FAILED(r->get_Name(&b))) continue;
        bool same = b && _wcsicmp(b, wanted.c_str()) == 0;
        SysFreeString(b);
        if (!same) continue;
        choc::value::Value copy;
        if (!copyRule(r.p, copy, error)) return false;
        out.addArrayElement(copy);
    }
    if (out.size() == 0) error = "cannot read the firewall rule '" + name + "' that is there";
    return error.empty();
}

/// Rollback: the rules named like the entry are again those of `kept` (copyRules).
bool restoreRules(MSIHANDLE install, const Entry& e, const choc::value::ValueView& kept, std::string& error) {
    ComInit com;
    Com<INetFwRules> rules;
    if (!openRules(rules, error)) return false;
    std::string name = e.get("name");
    if (name.empty() || windowsRule(rules.p, name)) return true;  // refused before anything changed
    removeRules(rules.p, name);
    for (uint32_t i = 0; i < kept.size(); ++i)
        if (!addRuleCopy(rules.p, kept[i], error)) {
            error = "could not put back the firewall rule '" + name + "': " + error;
            return false;
        }
    log(install, kept.size() ? "put back firewall rule '" + name + "'" : "removed firewall rule '" + name + "'");
    return true;
}

bool firewall(MSIHANDLE install, const Entry& e, bool add, const Keep& keep, std::string& error) {
    ComInit com;
    Com<INetFwRules> rules;
    if (!openRules(rules, error)) return false;
    HRESULT h = S_OK;
    std::string name = e.get("name");
    if (name.empty()) {
        error = "the rule name is empty";
        return false;
    }
    if (windowsRule(rules.p, name)) {
        error = "'" + name + "' is the name of a firewall rule of Windows; it is left as it is";
        return false;
    }
    // Before the old rule goes. An empty setting of a rule means every program, port or address.
    if (add)
        for (auto [key, every] : {std::pair{"program", "program"}, std::pair{"port", "port"}, std::pair{"remoteAddresses", "address"}})
            if (resolvedEmpty(e, key)) {
                error = std::string("`") + key + "` resolved to an empty value; the rule would apply to every " + every;
                return false;
            }
    if (keep) {
        choc::value::Value before;
        std::string why;
        if (!copyRules(rules.p, name, before, why) || !keep(before, why)) {
            if (add) {
                error = why;
                return false;
            }
            log(install, "a rollback will not put back firewall rule '" + name + "': " + why);  // an uninstall goes on
        }
    }
    removeRules(rules.p, name);
    if (!add) {
        log(install, "removed firewall rule '" + name + "'");
        return true;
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

bool connectTasks(Com<ITaskService>& svc, std::string& error) {
    HRESULT h = CoCreateInstance(__uuidof(TaskScheduler), nullptr, CLSCTX_INPROC_SERVER, __uuidof(ITaskService),
                                 reinterpret_cast<void**>(svc.put()));
    VARIANT empty;
    VariantInit(&empty);
    if (SUCCEEDED(h)) h = svc->Connect(empty, empty, empty, empty);
    if (FAILED(h)) error = "cannot connect to the Task Scheduler (" + hr(h) + ")";
    return SUCCEEDED(h);
}

bool notFound(HRESULT h) { return h == HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND) || h == HRESULT_FROM_WIN32(ERROR_PATH_NOT_FOUND); }

/// Where a task is, or will be: the folders that exist (chain[0] is the root), and the task if it exists.
struct TaskPlace {
    std::vector<std::string> parts;
    std::string name, path, full;
    std::vector<Com<ITaskFolder>> chain;
    size_t folders = 0;  // how many of `parts` exist
    Com<IRegisteredTask> task;

    bool open(ITaskService* svc, const Entry& e, std::string& error) {
        parts = folderParts(e.get("folder"));
        name = e.get("name");
        for (auto& p : parts) path += "\\" + p;
        full = path + "\\" + name;
        chain = std::vector<Com<ITaskFolder>>(parts.size() + 1);
        HRESULT h = svc->GetFolder(Bstr("\\").b, chain[0].put());
        std::string at;
        while (SUCCEEDED(h) && folders < parts.size()) {
            at += "\\" + parts[folders];
            h = svc->GetFolder(Bstr(at).b, chain[folders + 1].put());
            if (SUCCEEDED(h)) ++folders;
        }
        if (SUCCEEDED(h)) h = chain.back()->GetTask(Bstr(name).b, task.put());
        if (FAILED(h) && !notFound(h)) {
            error = "cannot open the scheduled task " + full + " (" + hr(h) + ")";
            return false;
        }
        return true;
    }

    /// As LocalSystem: whether the task and its folders belong to the administrators. A user can make folders and tasks
    /// under the root; as the owner they could change the task after it was registered over theirs.
    bool trusted(std::string& error) {
        std::string at, who;
        auto check = [&](HRESULT h, BSTR sddl, const std::string& what) {
            bool ok = SUCCEEDED(h) && sddl && ownedByAdministrators(sddl, who);
            SysFreeString(sddl);
            if (!ok)
                error = what + " is there already and is owned by " + (SUCCEEDED(h) ? who : "an account that cannot be read (" + hr(h) + ")") +
                        ", not by SYSTEM or Administrators: its owner could change what the task runs. Delete it in the Task Scheduler and "
                        "install again";
            return ok;
        };
        for (size_t i = 0; i < folders; ++i) {
            at += "\\" + parts[i];
            BSTR sddl = nullptr;
            HRESULT h = chain[i + 1]->GetSecurityDescriptor(OWNER_SECURITY_INFORMATION, &sddl);
            if (!check(h, sddl, "the task folder " + at)) return false;
        }
        if (!task.p) return true;
        BSTR sddl = nullptr;
        HRESULT h = task->GetSecurityDescriptor(OWNER_SECURITY_INFORMATION, &sddl);
        return check(h, sddl, "the scheduled task " + full);
    }

    /// Registers the task, in folders that are made as needed. A folder or a task that somebody made since open() is an
    /// error, not taken over: it was not checked.
    bool put(const std::string& xml, const std::string& user, TASK_LOGON_TYPE logon, std::string& error) {
        VARIANT empty;
        VariantInit(&empty);
        std::string at;
        for (size_t i = 0; i < parts.size(); ++i) {
            at += "\\" + parts[i];
            if (i < folders) continue;
            HRESULT h = chain[i]->CreateFolder(Bstr(parts[i]).b, empty, chain[i + 1].put());
            if (FAILED(h)) {
                error = "cannot create the task folder " + at + " (" + hr(h) + ")";
                return false;
            }
            folders = i + 1;
        }
        VARIANT account;
        VariantInit(&account);
        account.vt = VT_BSTR;
        account.bstrVal = SysAllocString(widen(user).c_str());
        Com<IRegisteredTask> made;
        HRESULT h = chain.back()->RegisterTask(Bstr(name).b, Bstr(xml).b, task.p ? TASK_UPDATE : TASK_CREATE, account, empty, logon, empty,
                                               made.put());
        VariantClear(&account);
        if (FAILED(h)) {
            error = "cannot register the scheduled task " + full + " (" + hr(h) + ")";
            return false;
        }
        std::swap(task.p, made.p);
        return true;
    }

    /// Deletes the task, and its folders that are then empty (not the root).
    void remove(MSIHANDLE install) {
        if (folders < parts.size()) return;  // nothing to delete
        if (SUCCEEDED(chain.back()->DeleteTask(Bstr(name).b, 0))) log(install, "deleted scheduled task " + full);
        for (size_t i = parts.size(); i > 0; --i) {
            Com<IRegisteredTaskCollection> tasks;
            Com<ITaskFolderCollection> below;
            LONG nt = 1, nf = 1;
            if (SUCCEEDED(chain[i]->GetTasks(TASK_ENUM_HIDDEN, tasks.put()))) tasks->get_Count(&nt);
            if (SUCCEEDED(chain[i]->GetFolders(0, below.put()))) below->get_Count(&nf);
            if (nt != 0 || nf != 0) break;
            if (FAILED(chain[i - 1]->DeleteFolder(Bstr(parts[i - 1]).b, 0))) break;
        }
    }

    /// Who may do what with the task (its DACL, as SDDL).
    std::string access() {
        BSTR sddl = nullptr;
        std::string text;
        if (task.p && SUCCEEDED(task->GetSecurityDescriptor(DACL_SECURITY_INFORMATION, &sddl))) text = textOf(sddl);
        SysFreeString(sddl);
        return text;
    }

    /// A copy of the task for restoreTask: an object, without members when there is no task. A task that runs with a
    /// password, or as a user who is not signed in, is refused: Windows gives it back only to somebody with that password.
    bool copy(choc::value::Value& out, std::string& error) {
        out = choc::value::createObject("task");
        if (!task.p) return true;
        BSTR xml = nullptr, user = nullptr, group = nullptr;
        TASK_LOGON_TYPE logon = TASK_LOGON_NONE;
        Com<ITaskDefinition> definition;
        Com<IPrincipal> principal;
        HRESULT h = task->get_Xml(&xml);
        if (SUCCEEDED(h)) h = task->get_Definition(definition.put());
        if (SUCCEEDED(h)) h = definition->get_Principal(principal.put());
        if (SUCCEEDED(h)) h = principal->get_UserId(&user);
        if (SUCCEEDED(h)) h = principal->get_GroupId(&group);
        if (SUCCEEDED(h)) h = principal->get_LogonType(&logon);
        std::string account = textOf(user), members = textOf(group);
        if (!members.empty()) {
            account = members;
            logon = TASK_LOGON_GROUP;
        } else if (serviceAccount(account)) {
            logon = TASK_LOGON_SERVICE_ACCOUNT;
        }
        std::string rights = access();
        if (FAILED(h) || rights.empty()) {
            error = "cannot read the scheduled task " + full + " that is there (" + hr(h) + ")";
        } else if (logon == TASK_LOGON_PASSWORD || logon == TASK_LOGON_S4U || logon == TASK_LOGON_INTERACTIVE_TOKEN_OR_PASSWORD) {
            error = "the scheduled task " + full + " is there already and runs as " + account +
                    " whether the user is signed in or not: a rollback could not put it back without the password. Delete it in the Task "
                    "Scheduler, or let it run only when the user is signed in";
        } else {
            out.addMember("xml", textOf(xml));
            out.addMember("user", account);
            out.addMember("logon", int64_t(logon));
            out.addMember("access", rights);
        }
        for (BSTR b : {xml, user, group}) SysFreeString(b);
        return error.empty();
    }

    static bool serviceAccount(const std::string& name) {
        BYTE sid[SECURITY_MAX_SID_SIZE];
        wchar_t domain[256];
        DWORD n = sizeof sid, d = 256;
        SID_NAME_USE use;
        PSID parsed = nullptr;
        auto w = widen(name);
        auto known = [](PSID s) {
            return IsWellKnownSid(s, WinLocalSystemSid) || IsWellKnownSid(s, WinLocalServiceSid) || IsWellKnownSid(s, WinNetworkServiceSid);
        };
        if (ConvertStringSidToSidW(w.c_str(), &parsed)) {
            bool r = known(parsed);
            LocalFree(parsed);
            return r;
        }
        return LookupAccountNameW(nullptr, w.c_str(), sid, &n, domain, &d, &use) && known(sid);
    }
};

/// Rollback: the task of the entry is again the one of `kept` (TaskPlace::copy), or there is none.
bool restoreTask(MSIHANDLE install, const Entry& e, const choc::value::ValueView& kept, std::string& error) {
    ComInit com;
    Com<ITaskService> svc;
    TaskPlace place;
    if (!connectTasks(svc, error) || !place.open(svc.p, e, error)) return false;
    if (!kept.hasObjectMember("xml")) {
        place.remove(install);
        return true;
    }
    if ((runningAsSystem() && !place.trusted(error)) ||
        !place.put(std::string(kept["xml"].getString()), std::string(kept["user"].getString()),
                   TASK_LOGON_TYPE(kept["logon"].getWithDefault<int64_t>(0)), error)) {
        // Not the task of an installation that failed, either.
        place.remove(install);
        error = "could not put back the scheduled task that was there: " + error;
        return false;
    }
    log(install, "put back scheduled task " + place.full);
    // A task that had to be made again has the permissions of a new one.
    std::string access(kept["access"].getString());
    if (place.access() == access) return true;
    HRESULT h = place.task->SetSecurityDescriptor(Bstr(access).b, TASK_DONT_ADD_PRINCIPAL_ACE);
    if (FAILED(h)) error = "could not put back the permissions of the scheduled task " + place.full + " (" + hr(h) + ")";
    return SUCCEEDED(h);
}

bool scheduledTask(MSIHANDLE install, const Entry& e, bool add, const Keep& keep, std::string& error) {
    ComInit com;
    Com<ITaskService> svc;
    if (!connectTasks(svc, error)) return false;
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
    TaskPlace place;
    if (!place.open(svc.p, e, error)) return false;
    std::string why;
    bool trusted = !runningAsSystem() || place.trusted(why);
    if (add && !trusted) {
        error = why;
        return false;
    }
    if (keep) {
        // A task that a user can change is not put back as LocalSystem.
        choc::value::Value before;
        if (!trusted || !place.copy(before, why) || !keep(before, why)) {
            if (add) {
                error = why;
                return false;
            }
            log(install, "a rollback will not put back scheduled task " + place.full + ": " + why);  // an uninstall goes on
        }
    }
    if (!add) {
        place.remove(install);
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
    if (!place.put(taskXml(e, user), user, logon, error)) return false;
    log(install, "registered scheduled task " + place.full + " (runs as " + user + ")");
    return true;
}

/// Runs the firewall rule or the task `e` in direction `op` (install/remove), or its rollback.
bool ruleOrTaskAction(MSIHANDLE install, const Entry& e, const std::string& op, bool rollback, bool rollbackEnabled,
                      const std::string& upgradeCode, std::string& error) {
    const bool rule = e.kind == "firewall";
    const std::string record = keptName(e.id, op);
    Records rec(upgradeCode);
    if (rollback) {
        std::string text;
        if (!rec.getBinary(record, text)) return true;  // nothing was changed
        rec.remove(record);
        try {
            auto kept = choc::json::parse(text);
            return rule ? restoreRules(install, e, kept, error) : restoreTask(install, e, kept, error);
        } catch (const std::exception& x) {
            error = std::string("invalid record for the rollback: ") + x.what();
            return false;
        }
    }
    rec.remove(record);  // of an installation that was cut off
    Keep keep;
    if (rollbackEnabled)
        keep = [&](const choc::value::Value& before, std::string& why) {
            if (rec.setBinary(record, choc::json::toString(before))) return true;
            why = "cannot keep what is there for a rollback";
            return false;
        };
    return rule ? firewall(install, e, op == "install", keep, error) : scheduledTask(install, e, op == "install", keep, error);
}

// =================================================================== configuration edits
// The copy of an edited file lives in the records (the registry), not next to the file: a copy in
// the file's folder is a file that a user may be able to plant or replace, and LocalSystem would
// copy it over the edited file on rollback.
constexpr size_t kMaxCopy = 4 * 1024 * 1024;

/// The record with the content of the file of edit `id` before direction `op` (install/remove).
std::string copyName(const std::string& id, const std::string& op) { return id + ".copy-" + op; }

/// Keeps the content of `file` as `name` in the records. A missing file has no copy.
bool backup(Records& rec, const std::string& name, const ConfigFile& file, std::string& error) {
    rec.remove(name);
    if (file.missing()) return true;
    std::string data;
    if (!file.read(data, error)) return false;
    if (data.size() > kMaxCopy) {
        error = "the file is larger than 4 MB, too large to back up for a rollback";
        return false;
    }
    if (!rec.setBinary(name, data)) {
        error = "cannot back up the file (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    return true;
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

/// Rollback: the file of the edit, and what the records say about it, are again as before direction `op`.
bool restoreConfig(MSIHANDLE install, const Entry& e, const std::string& op, Records& rec, std::string& error) {
    std::string text, data;
    if (!rec.getBinary(keptName(e.id, op), text)) return true;  // nothing was changed
    bool copied = rec.getBinary(copyName(e.id, op), data);
    rec.remove(keptName(e.id, op));
    rec.remove(copyName(e.id, op));
    try {
        auto kept = choc::json::parse(text);
        for (auto [member, name] : {std::pair{"original", e.id}, std::pair{"state", e.id + ".state"}}) {
            if (kept.hasObjectMember(member)) rec.set(name, std::string(kept[member].getString()));
            else rec.remove(name);
        }
    } catch (const std::exception& x) {
        error = std::string("invalid record for the rollback: ") + x.what();
        return false;
    }
    if (!copied) return true;  // there was no file
    std::string file = e.get("file");
    ConfigFile target;
    if (!target.open(widen(file), runningAsSystem(), error) || !target.write(data, error)) {
        error = "could not restore " + file + " from its backup: " + error;
        return false;
    }
    log(install, "restored " + file);
    return true;
}

/// Runs the configuration edit `e` in direction `op` (install/remove), or its rollback.
bool configEditAction(MSIHANDLE install, const Entry& e, const std::string& op, bool rollback, bool rollbackEnabled,
                      const std::string& upgradeCode, std::string& error) {
    Records rec(upgradeCode);
    if (rollback) return restoreConfig(install, e, op, rec, error);
    // Of an installation that was cut off.
    rec.remove(keptName(e.id, op));
    rec.remove(copyName(e.id, op));
    std::string file = e.get("file");
    // As LocalSystem only files that a user cannot redirect: the folders and the file belong to the
    // administrators, and no link leads elsewhere. The file stays open until the end of this
    // function, and everything below goes through it: its path could lead elsewhere by then.
    ConfigFile target;
    if (!target.open(widen(file), runningAsSystem(), error)) {
        error = "the file " + file + " " + error + "; per-machine installations only edit files that only administrators can change";
        return false;
    }
    auto edit = configEdit(e, file);
    std::string original = rec.get(e.id), state = rec.get(e.id + ".state");
    auto keep = [&](std::string& why) {
        auto kept = choc::value::createObject("edit");
        if (!original.empty()) kept.addMember("original", original);
        if (!state.empty()) kept.addMember("state", state);
        if (!rec.setBinary(keptName(e.id, op), choc::json::toString(kept))) {
            why = "cannot keep the records of the edit for a rollback";
            return false;
        }
        return backup(rec, copyName(e.id, op), target, why);
    };
    if (op == "install") {
        if (target.missing()) {
            error = "the file " + file + " does not exist";
            return false;
        }
        if (rollbackEnabled && !keep(error)) {
            error = file + ": " + error;
            return false;
        }
        // Keep the first original (a repair or an upgrade edits the file again), but not one that was just put back: the
        // old version's edit was undone earlier in this upgrade, and its record goes with the commit.
        bool first = original.empty() || state == "removing";
        ConfigOriginal o;
        if (!applyConfigEdit(target, edit, first ? &o : nullptr, error)) {
            error = file + ": " + error;
            return false;
        }
        if (first) {
            rec.set(e.id, o.toJson());
            rec.set(e.id + ".state", rollbackEnabled ? "pending" : "done");
        }
        log(install, "edited " + file + " (" + edit.action + " " + edit.path + ")");
        return true;
    }
    ConfigOriginal o;
    if (original.empty() || !ConfigOriginal::fromJson(original, o)) return true;  // never applied
    std::string why;
    if (rollbackEnabled && !keep(why)) log(install, "no backup of " + file + " for a rollback: " + why);
    if (!restoreConfigEdit(target, edit, o, why))
        log(install, "could not undo the edit of " + file + ": " + why);  // an uninstall goes on
    else
        log(install, "undid the edit of " + file + " (" + edit.path + ")");
    if (rollbackEnabled) {
        rec.set(e.id + ".state", "removing");
    } else {
        rec.remove(e.id);
        rec.remove(e.id + ".state");
    }
    return true;
}

/// The installation succeeded: deletes what was kept for a rollback and settles the records.
UINT commit(MSIHANDLE, const std::vector<std::string>& data) {
    {
        Records rec(data[3]);
        auto ends = [](const std::string& s, const std::string& tail) {
            return s.size() > tail.size() && s.compare(s.size() - tail.size(), tail.size(), tail) == 0;
        };
        for (auto& name : rec.names()) {
            if (ends(name, ".copy") || ends(name, copyName("", "install")) || ends(name, copyName("", "remove")) ||
                ends(name, keptName("", "install")) || ends(name, keptName("", "remove"))) {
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
    std::string error;
    bool ok = true;
    if (e.kind == "firewall" || e.kind == "scheduledTask") {
        ok = ruleOrTaskAction(install, e, op, rollback, rollbackEnabled, data[3], error);
        pruneRecords(data[3]);
    } else if (e.kind == "configEdit") {
        ok = configEditAction(install, e, op, rollback, rollbackEnabled, data[3], error);
        pruneRecords(data[3]);  // e.g. after a rollback, or an edit that failed
    } else {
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
