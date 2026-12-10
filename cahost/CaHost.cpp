// Kompou custom action host (0BSD, see cahost/LICENSE).
//
// A Windows Installer DLL custom action (type 1, stored in the Binary table as
// "KompouCaHost") that runs JavaScript with QuickJS (via choc).
//
// Security model: code only ever comes from the package itself; nothing is read from
// the file system or the network.
//   * Immediate actions read their script from the package's Binary table.
//   * Deferred, rollback and commit actions (which may run as LocalSystem) run a script
//     that kompou embedded in this DLL when it built the package (RCDATA resource
//     KOMPOU_DEFERRED_SCRIPTS, a JSON object action -> code). CustomActionData only
//     names the action and carries its data; it never carries code. It is set by a type 51
//     action ("<id>_Schedule"), which Windows Installer runs itself: no code of the user's
//     session prepares it, and even a forged one could only name another script of the same
//     package.
//
// The native actions (firewall rules, configuration file edits, scheduled tasks, closing
// applications) are in Native.cpp.
//
// Entry point (CustomAction.Target):
//   RunScript  immediate: runs the script of the action named by the KompouCurrentAction
//              property (set by "<id>_Select", a type 51 action);
//              deferred/rollback/commit: CustomActionData is "<action>|~|<data>" (the
//              formatted data of the action); runs the embedded script of <action>.
#include <windows.h>
#include <msi.h>
#include <msiquery.h>

#include "Util.h"
#include "js/QuickJS.h"
#include <choc/text/choc_JSON.h>

#include <string>

extern "C" IMAGE_DOS_HEADER __ImageBase;  // this DLL's module handle

using namespace kompou::cahost;

namespace kompou::cahost {

std::string resourceText(const wchar_t* name) {
    auto module = reinterpret_cast<HMODULE>(&__ImageBase);
    HRSRC res = FindResourceW(module, name, MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    HGLOBAL h = res ? LoadResource(module, res) : nullptr;
    const char* data = h ? static_cast<const char*>(LockResource(h)) : nullptr;
    DWORD size = res ? SizeofResource(module, res) : 0;
    return data && size ? std::string(data, size) : std::string();
}

} // namespace kompou::cahost

namespace {

/// Reads the script of immediate action `action` from the KompouScript and Binary tables of the
/// running package.
bool loadScript(MSIHANDLE install, const std::string& action, std::string& code) {
    Handle db{MsiGetActiveDatabase(install)};
    if (!db.h) {
        log(install, "cannot open the active database (is this a deferred action?)");
        return false;
    }
    std::string binaryKey;
    {
        Handle view, params{MsiCreateRecord(1)}, rec;
        MsiRecordSetStringW(params.h, 1, widen(action).c_str());
        if (MsiDatabaseOpenViewW(db.h, L"SELECT `Binary_` FROM `KompouScript` WHERE `Action` = ?", &view.h) !=
                ERROR_SUCCESS ||
            MsiViewExecute(view.h, params.h) != ERROR_SUCCESS || MsiViewFetch(view.h, &rec.h) != ERROR_SUCCESS) {
            log(install, "no KompouScript row for action '" + action + "'");
            return false;
        }
        binaryKey = recordString(rec.h, 1);
    }
    {
        Handle view, params{MsiCreateRecord(1)}, rec;
        MsiRecordSetStringW(params.h, 1, widen(binaryKey).c_str());
        if (MsiDatabaseOpenViewW(db.h, L"SELECT `Data` FROM `Binary` WHERE `Name` = ?", &view.h) != ERROR_SUCCESS ||
            MsiViewExecute(view.h, params.h) != ERROR_SUCCESS || MsiViewFetch(view.h, &rec.h) != ERROR_SUCCESS) {
            log(install, "Binary row '" + binaryKey + "' not found");
            return false;
        }
        char buf[16384];
        for (;;) {
            DWORD n = sizeof buf;
            if (MsiRecordReadStream(rec.h, 1, buf, &n) != ERROR_SUCCESS || n == 0) break;
            code.append(buf, n);
        }
    }
    return true;
}

/// Reads the script of deferred action `action` from the KOMPOU_DEFERRED_SCRIPTS resource
/// that kompou embedded in this DLL for the package being installed.
bool embeddedScript(MSIHANDLE install, const std::string& action, std::string& code) {
    std::string text = resourceText(L"KOMPOU_DEFERRED_SCRIPTS");
    if (text.empty()) {
        log(install, "this host DLL has no embedded deferred scripts (it was not prepared by kompou build)");
        return false;
    }
    try {
        auto scripts = choc::json::parse(text);
        if (!scripts.isObject() || !scripts.hasObjectMember(action) || !scripts[action].isString()) {
            log(install, "no embedded script for deferred action '" + action + "'");
            return false;
        }
        code = std::string(scripts[action].getString());
        return true;
    } catch (const std::exception& e) {
        log(install, std::string("invalid embedded deferred scripts: ") + e.what());
        return false;
    }
}

UINT runJs(MSIHANDLE install, const std::string& action, const std::string& mode, const std::string& data,
           const std::string& code) {
    try {
        auto ctx = kompou::js::createContext();
        bool immediate = mode == "immediate";
        ctx.registerFunction("__s_info", [&](choc::javascript::ArgumentList) -> choc::value::Value {
            auto o = choc::value::createObject("Info");
            o.addMember("action", action);
            o.addMember("mode", mode);
            o.addMember("data", data);
            return o;
        });
        ctx.registerFunction("__s_property", [&](choc::javascript::ArgumentList a) -> choc::value::Value {
            return choc::value::createString(getProperty(install, a.get<std::string>(0)));
        });
        ctx.registerFunction("__s_setProperty", [&](choc::javascript::ArgumentList a) -> choc::value::Value {
            if (!immediate) throw choc::javascript::Error("setProperty() is only available in immediate custom actions");
            UINT rc = MsiSetPropertyW(install, widen(a.get<std::string>(0)).c_str(), widen(a.get<std::string>(1)).c_str());
            if (rc != ERROR_SUCCESS) throw choc::javascript::Error("MsiSetProperty failed: " + std::to_string(rc));
            return {};
        });
        ctx.registerFunction("__s_format", [&](choc::javascript::ArgumentList a) -> choc::value::Value {
            return choc::value::createString(formatText(install, a.get<std::string>(0)));
        });
        ctx.registerFunction("__s_evaluateCondition", [&](choc::javascript::ArgumentList a) -> choc::value::Value {
            auto r = MsiEvaluateConditionW(install, widen(a.get<std::string>(0)).c_str());
            if (r == MSICONDITION_ERROR) throw choc::javascript::Error("invalid condition: " + a.get<std::string>(0));
            return choc::value::createBool(r == MSICONDITION_TRUE);
        });
        ctx.registerFunction("__s_log", [&](choc::javascript::ArgumentList a) -> choc::value::Value {
            log(install, "[" + action + "] " + a.get<std::string>(0));
            return {};
        });

        auto result = ctx.evaluateExpression(
            "(function () {\n"
            "var info = __s_info();\n"
            "globalThis.console = { log: (...a) => __s_log(a.map(String).join(' ')),"
            " warn: (...a) => __s_log('warning: ' + a.map(String).join(' ')),"
            " error: (...a) => __s_log('error: ' + a.map(String).join(' ')) };\n"
            "var api = Object.freeze({ defineCustomAction: function (f) { return f; } });\n"
            "var require = function (n) { if (n === 'kompou') return api;"
            " throw new Error('custom action scripts cannot import \"' + n + '\" at run time; bundle it instead'); };\n"
            "var module = { exports: {} };\n"
            "(function (module, exports, require) {\n" +
            code +
            "\n})(module, module.exports, require);\n"
            "var fn = module.exports && (typeof module.exports === 'function' ? module.exports : module.exports.default);\n"
            "if (typeof fn !== 'function') throw new Error('the script must `export default` a function (session) => result');\n"
            "var session = Object.freeze({ action: info.action, mode: info.mode, data: info.data,\n"
            "  property: function (n) { return __s_property(String(n)); },\n"
            "  setProperty: function (n, v) { __s_setProperty(String(n), String(v)); },\n"
            "  format: function (t) { return __s_format(String(t)); },\n"
            "  evaluateCondition: function (c) { return __s_evaluateCondition(String(c)); },\n"
            "  log: function (m) { __s_log(String(m)); } });\n"
            "var r = fn(session);\n"
            "if (r && typeof r.then === 'function') throw new Error('custom actions must be synchronous (do not return a Promise)');\n"
            "return r === undefined || r === null ? 'success' : String(r);\n"
            "})()");
        std::string r = result.isString() ? std::string(result.getString()) : "success";
        if (r == "success") return ERROR_SUCCESS;
        if (r == "skip") return ERROR_NO_MORE_ITEMS;
        if (r == "cancel") return ERROR_INSTALL_USEREXIT;
        if (r != "failure") log(install, "[" + action + "] unknown result '" + r + "'; treating it as failure");
        return ERROR_INSTALL_FAILURE;
    } catch (const std::exception& e) {
        log(install, "[" + action + "] script error: " + e.what());
        return ERROR_INSTALL_FAILURE;
    }
}

} // namespace

extern "C" UINT __stdcall RunScript(MSIHANDLE install) {
    if (MsiGetMode(install, MSIRUNMODE_SCHEDULED) || MsiGetMode(install, MSIRUNMODE_ROLLBACK) ||
        MsiGetMode(install, MSIRUNMODE_COMMIT)) {
        std::string mode = MsiGetMode(install, MSIRUNMODE_ROLLBACK) ? "rollback"
                         : MsiGetMode(install, MSIRUNMODE_COMMIT)   ? "commit"
                                                                    : "deferred";
        // "<action>|~|<data>"; the data may contain the separator too.
        auto cad = getProperty(install, "CustomActionData");
        size_t sep = cad.find("|~|");
        if (sep == std::string::npos || sep == 0) {
            log(install, "invalid CustomActionData for a deferred script action (was its _Schedule action run?)");
            return ERROR_INSTALL_FAILURE;
        }
        std::string action = cad.substr(0, sep), data = cad.substr(sep + 3);
        // The code comes from this DLL, never from CustomActionData (see the security model above).
        std::string code;
        if (!embeddedScript(install, action, code)) return ERROR_INSTALL_FAILURE;
        return runJs(install, action, mode, data, code);
    }
    auto action = getProperty(install, "KompouCurrentAction");
    std::string code;
    if (action.empty() || !loadScript(install, action, code)) return ERROR_INSTALL_FAILURE;
    return runJs(install, action, "immediate", "", code);
}
