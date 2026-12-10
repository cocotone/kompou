#include "lint/Lint.h"

#include "core/Text.h"

#include <cctype>
#include <filesystem>
#include <fstream>
#include <regex>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::lint {

namespace {

// ---------------------------------------------------------------------------
// A small JavaScript tokenizer. The lint looks at two things only:
//   * function calls (an identifier followed by "("), e.g. copyFileSync(...)
//   * the contents of string literals, e.g. "reg add HKLM\\..."
// so comments, variable names and prose in log messages do not trigger warnings.

struct Token {
    enum class Kind { Identifier, String, Punct, Other } kind;
    std::string text;
};

bool identStart(char c) { return std::isalpha(static_cast<unsigned char>(c)) || c == '_' || c == '$' || (c & 0x80); }
bool identPart(char c) { return identStart(c) || std::isdigit(static_cast<unsigned char>(c)); }

std::vector<Token> tokenize(const std::string& s) {
    std::vector<Token> out;
    std::vector<int> templateDepth;  // brace depth at which each open template literal resumes
    int braceDepth = 0;
    size_t i = 0;
    auto regexAllowed = [&]() {
        if (out.empty()) return true;
        auto& t = out.back();
        if (t.kind == Token::Kind::Punct) return t.text != ")" && t.text != "]" && t.text != "}";
        if (t.kind == Token::Kind::Identifier)
            return t.text == "return" || t.text == "typeof" || t.text == "case" || t.text == "in" || t.text == "of";
        return false;
    };
    // Reads template literal text up to the closing backtick or "${".
    auto readTemplate = [&]() {
        std::string text;
        while (i < s.size()) {
            if (s[i] == '\\' && i + 1 < s.size()) { text += s[i + 1]; i += 2; continue; }
            if (s[i] == '`') { ++i; out.push_back({Token::Kind::String, text}); return; }
            if (s[i] == '$' && i + 1 < s.size() && s[i + 1] == '{') {
                i += 2;
                out.push_back({Token::Kind::String, text});
                templateDepth.push_back(braceDepth);
                ++braceDepth;
                return;
            }
            text += s[i++];
        }
        out.push_back({Token::Kind::String, text});
    };
    while (i < s.size()) {
        char c = s[i];
        if (std::isspace(static_cast<unsigned char>(c))) { ++i; continue; }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            continue;
        }
        if (c == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            auto e = s.find("*/", i + 2);
            i = e == std::string::npos ? s.size() : e + 2;
            continue;
        }
        if (c == '"' || c == '\'') {
            std::string text;
            ++i;
            while (i < s.size() && s[i] != c && s[i] != '\n') {
                if (s[i] == '\\' && i + 1 < s.size()) {
                    char n = s[i + 1];
                    text += n == 'n' ? '\n' : n == 't' ? '\t' : n;
                    i += 2;
                    continue;
                }
                text += s[i++];
            }
            ++i;
            out.push_back({Token::Kind::String, text});
            continue;
        }
        if (c == '`') {
            ++i;
            readTemplate();
            continue;
        }
        if (c == '/' && regexAllowed()) {
            // Regular expression literal: skip it (its text is a pattern, not a command).
            ++i;
            bool inClass = false;
            while (i < s.size() && s[i] != '\n') {
                if (s[i] == '\\') { i += 2; continue; }
                if (s[i] == '[') inClass = true;
                else if (s[i] == ']') inClass = false;
                else if (s[i] == '/' && !inClass) { ++i; break; }
                ++i;
            }
            while (i < s.size() && identPart(s[i])) ++i;
            out.push_back({Token::Kind::Other, "/re/"});
            continue;
        }
        if (identStart(c)) {
            size_t b = i;
            while (i < s.size() && identPart(s[i])) ++i;
            out.push_back({Token::Kind::Identifier, s.substr(b, i - b)});
            continue;
        }
        if (std::isdigit(static_cast<unsigned char>(c))) {
            while (i < s.size() && (std::isalnum(static_cast<unsigned char>(s[i])) || s[i] == '.')) ++i;
            out.push_back({Token::Kind::Other, "0"});
            continue;
        }
        if (c == '{') ++braceDepth;
        if (c == '}') {
            --braceDepth;
            if (!templateDepth.empty() && braceDepth == templateDepth.back()) {
                templateDepth.pop_back();
                ++i;
                readTemplate();
                continue;
            }
        }
        out.push_back({Token::Kind::Punct, std::string(1, c)});
        ++i;
    }
    return out;
}

struct Rule {
    const char* code;
    std::regex calls;    // matched against called function names (whole name)
    std::regex strings;  // searched in string literal contents
    const char* what;
    const char* fix;
};

const std::vector<Rule>& rules() {
    using std::regex;
    auto icase = std::regex::icase | std::regex::ECMAScript;
    auto exact = std::regex::ECMAScript;
    static const std::vector<Rule> r = {
        {"LINT-CA001", regex(R"(Reg(Write|Read|Delete|SetValue\w*|CreateKey\w*|DeleteKey\w*|DeleteValue\w*|OpenKey\w*))", exact),
         regex(R"(HKEY_|^HK(LM|CU|CR|U)\b|\breg(\.exe)?\s+(add|delete|import)\b|^Software\\)", icase),
         "looks like it reads or writes the registry",
         "Use `registry: [...]` on a component (Registry table), or `searches` (AppSearch/RegLocator) to read.\n"
         "Registry rows are rolled back and removed on uninstall automatically."},
        {"LINT-CA002", regex(R"(mkdir(Sync)?|CreateDirectory\w*|createFolder|CreateFolder)", exact),
         regex(R"(^\s*(mkdir|md)\s)", icase), "looks like it creates folders",
         "Use `createFolders: [\"<DirId>\"]` on a component (CreateFolder table)."},
        {"LINT-CA003", regex(R"(copyFile(Sync)?|CopyFile\w*|moveFile(Sync)?|MoveFile\w*|cpSync|CopyFolder|MoveFolder)", exact),
         regex(R"(^\s*(copy|xcopy|robocopy|move)\s)", icase), "looks like it copies or moves files",
         "Install files with `files: [...]` (File table) or use the DuplicateFile/MoveFile tables."},
        {"LINT-CA004", regex(R"(unlink(Sync)?|rmdir(Sync)?|rmSync|DeleteFile\w*|deleteFile|removeFile|DeleteFolder|RemoveDirectory\w*)", exact),
         regex(R"(^\s*(del|erase|rmdir|rd)\s)", icase), "looks like it deletes files or folders",
         "Use `removeFiles: [{ directory, name, on }]` on a component (RemoveFile table)."},
        {"LINT-CA005", regex(R"(SetEnvironmentVariable\w*|setEnvironmentVariable)", exact),
         regex(R"(^\s*setx\s|\bPATH\s*=)", icase), "looks like it changes environment variables",
         "Use `environment: [{ name, value, part }]` on a component (Environment table)."},
        {"LINT-CA006", regex(R"(CreateService\w*|DeleteService|StartService\w*|ControlService\w*)", exact),
         regex(R"(\bsc(\.exe)?\s+(create|delete|start|stop|config)\b|New-Service|Set-Service)", icase),
         "looks like it manages Windows services",
         "Use `services: [...]` on the component that installs the service executable (ServiceInstall/ServiceControl)."},
        {"LINT-CA007", regex(R"(CreateShortcut)", exact), regex(R"(\.lnk$|WScript\.Shell)", icase),
         "looks like it creates shortcuts", "Use `shortcuts: [...]` on a component (Shortcut table)."},
        {"LINT-CA008", regex(R"(WritePrivateProfile\w*)", exact), regex(R"(\.ini$)", icase), "looks like it edits .ini files",
         "Use `iniFiles: [...]` on a component (IniFile table)."},
        // Native actions of the CA host: declared on a component, with rollback and uninstall.
        {"LINT-CA040", regex(R"(INetFwPolicy2|INetFwRule\w*)", exact),
         regex(R"(\bnetsh(\.exe)?\s+(advfirewall|firewall)\b|New-NetFirewallRule|Remove-NetFirewallRule|HNetCfg\.FwPolicy2)", icase),
         "looks like it changes Windows Firewall rules",
         "Use `firewall: [{ name, program, port }]` on a component: added with rollback, removed on uninstall."},
        {"LINT-CA041", regex(R"(ITaskService|RegisterTaskDefinition)", exact),
         regex(R"(\bschtasks(\.exe)?\s|Register-ScheduledTask|Unregister-ScheduledTask|Schedule\.Service)", icase),
         "looks like it registers scheduled tasks",
         "Use `scheduledTasks: [{ name, program, triggers }]` on a component: registered with rollback, deleted on uninstall."},
        {"LINT-CA042", regex(R"(TerminateProcess)", exact), regex(R"(\btaskkill(\.exe)?\s|Stop-Process)", icase),
         "looks like it ends running programs",
         "Use `closeApplications: { App: { target: \"app.exe\", terminate: true } }`: closed before the files change."},
    };
    return r;
}

std::string readSource(const ir::ScriptCustomAction& ca) {
    if (ca.scriptPath.empty()) return ca.bundledCode;
    std::ifstream f(fs::u8path(ca.scriptPath), std::ios::binary);
    if (!f) return ca.bundledCode;
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

/// Strips // and /* */ comments; string contents are kept (used by the property rules below).
std::string stripComments(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '/') {
            while (i < s.size() && s[i] != '\n') ++i;
            out += '\n';
        } else if (s[i] == '/' && i + 1 < s.size() && s[i + 1] == '*') {
            i += 2;
            while (i + 1 < s.size() && !(s[i] == '*' && s[i + 1] == '/')) ++i;
            ++i;
        } else {
            out += s[i];
        }
    }
    return out;
}

} // namespace

void run(const ir::Package& pkg, Diagnostics& d) {
    bool anyRollback = false;
    for (auto& ca : pkg.customActions) anyRollback |= ca.execute == "rollback";

    for (auto& ca : pkg.customActions) {
        auto raw = readSource(ca);
        auto src = stripComments(raw);
        auto tokens = tokenize(raw);
        for (auto& r : rules()) {
            bool hit = false;
            for (size_t i = 0; i < tokens.size() && !hit; ++i) {
                auto& t = tokens[i];
                if (t.kind == Token::Kind::Identifier && i + 1 < tokens.size() && tokens[i + 1].text == "(")
                    hit = std::regex_match(t.text, r.calls);
                else if (t.kind == Token::Kind::String)
                    hit = std::regex_search(t.text, r.strings);
            }
            if (hit) d.warning(r.code, ca.where, "custom action '" + ca.id + "' " + r.what, r.fix);
        }

        // Only sets properties to constants -> Property table / SetProperty (Type 51).
        static const std::regex setLiteral(R"(setProperty\s*\(\s*["'][^"']+["']\s*,\s*["'][^"'\[]*["']\s*\))");
        static const std::regex anyCall(R"(getProperty|property\s*\(|format\s*\(|\bif\b|\?|log\s*\()");
        if (std::regex_search(src, setLiteral) && !std::regex_search(src, anyCall))
            d.warning("LINT-CA010", ca.where, "custom action '" + ca.id + "' only sets properties to constant values",
                      "Use `properties: { NAME: \"value\" }` (Property table), or a Type 51 action via\n"
                      "p.table(\"CustomAction\").add({ Action, Type: 51, Source: \"NAME\", Target: \"[OTHER]\" }).");

        // Aborting the install from a script -> LaunchCondition.
        static const std::regex abortPattern(R"(return\s+["']failure["'])");
        if (ca.execute == "immediate" && std::regex_search(src, abortPattern) &&
            std::regex_search(src, std::regex(R"(getProperty|property\s*\()")))
            d.info("LINT-CA011", ca.where,
                   "custom action '" + ca.id + "' fails the install based on properties; if the check is a condition, "
                   "`launchConditions: [{ condition, message }]` (LaunchCondition table) is simpler and shows the message to the user.");

        if (ca.execute == "deferred" && !anyRollback)
            d.warning("LINT-CA020", ca.where, "deferred custom action '" + ca.id + "' has no rollback counterpart",
                      "If it changes the system, add a custom action with execute: \"rollback\" scheduled before it\n"
                      "so a failed install is undone. Ignore this if the action has no side effects.");
        if (ca.execute != "immediate" && !ca.impersonate)
            d.info("LINT-CA021", ca.where,
                   "custom action '" + ca.id + "' runs as LocalSystem (impersonate: false); it only receives CustomActionData.");
        bool uiOnly = !ca.sequences.empty();
        for (auto& s : ca.sequences) uiOnly &= s.table == "InstallUISequence";
        if (uiOnly)
            d.warning("LINT-CA030", ca.where, "custom action '" + ca.id + "' is only in InstallUISequence",
                      "Silent installs (msiexec /qn) skip the UI sequence. Schedule it in InstallExecuteSequence too\n"
                      "if the install depends on it.");
    }
}

} // namespace kompou::lint
