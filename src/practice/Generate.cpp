#include "practice/Generate.h"

#include "core/JsonWriter.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "linuxpkg/Check.h"
#include "linuxpkg/Folders.h"
#include "pkg/Check.h"
#include "pkg/Folders.h"
#include "practice/Practices.h"

#include <choc/text/choc_JSON.h>

#include <algorithm>
#include <cctype>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <optional>
#include <set>
#include <sstream>

namespace fs = std::filesystem;
using choc::value::ValueView;

namespace kompou::practice {

const char* const kProjectTsconfig = R"({
  "compilerOptions": {
    "target": "ES2020",
    "module": "ESNext",
    "moduleResolution": "Bundler",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": false
  },
  "include": ["installer.ts", "msi.d.ts", "**/*.ts"]
}
)";

namespace {

// ---- reading the practice

std::string str(const ValueView& v, const char* name) {
    if (!v.isObject() || !v.hasObjectMember(name)) return {};
    auto m = v[name];
    return m.isString() ? std::string(m.getString()) : std::string();
}

ValueView member(const ValueView& v, const char* name) {
    if (v.isObject() && v.hasObjectMember(name)) return v[name];
    return {};
}

std::vector<std::string> strings(const ValueView& v) {
    std::vector<std::string> out;
    if (v.isArray())
        for (uint32_t i = 0; i < v.size(); ++i)
            if (v[i].isString()) out.emplace_back(v[i].getString());
    return out;
}

/// The members of an object, in their order.
std::vector<std::pair<std::string, ValueView>> members(const ValueView& v) {
    std::vector<std::pair<std::string, ValueView>> out;
    if (v.isObject())
        for (uint32_t i = 0; i < v.size(); ++i) {
            auto m = v.getObjectMemberAt(i);
            out.emplace_back(m.name, m.value);
        }
    return out;
}

bool contains(const std::vector<std::string>& list, const std::string& s) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

bool readJson(const std::string& file, choc::value::Value& out, std::string& error) {
    std::ifstream f(fs::u8path(file), std::ios::binary);
    if (!f) {
        error = "cannot read " + file;
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    try {
        out = choc::json::parse(ss.str());
    } catch (const std::exception& e) {
        error = file + " is not JSON: " + e.what();
        return false;
    }
    if (!out.isObject() || str(out, "format") != "kompou-practice/1") {
        error = file + " is not a practice of this version of Kompou (format kompou-practice/1)";
        return false;
    }
    return true;
}

/// The values of a parameter all name members of `of` (targets, scopes): it chooses among them.
bool valuesAreMembersOf(const std::vector<std::string>& values, const ValueView& of) {
    if (values.empty() || !of.isObject()) return false;
    for (const auto& v : values)
        if (!of.hasObjectMember(v.c_str())) return false;
    return true;
}

std::set<std::string> archFolderNames(const ValueView& targets) {
    std::set<std::string> out;
    for (const auto& [id, t] : members(targets))
        for (const auto& [arch, folder] : members(member(member(t, "artifact"), "archFolders"))) out.insert(arch);
    return out;
}

/// The platform of a practice: that of its supported targets ("windows" when they say none).
std::string platformOf(const ValueView& p) {
    for (const auto& [id, t] : members(member(p, "targets"))) {
        auto supported = member(t, "supported");
        if (supported.isBool() && !supported.getBool()) continue;
        if (std::string platform = str(t, "platform"); !platform.empty()) return platform;
    }
    return "windows";
}

std::string platformName(const std::string& platform) {
    return platform == "macos" ? "macOS" : platform == "linux" ? "Linux" : platform == "windows" ? "Windows" : platform;
}

std::vector<Question> questionsOf(const ValueView& p) {
    std::vector<Question> out;
    ValueView targets = member(p, "targets"), scopes = member(p, "scopes"), sources = member(p, "sources");
    auto archs = archFolderNames(targets);
    for (const auto& [id, v] : members(member(p, "parameters"))) {
        Question q;
        q.id = id;
        q.type = str(v, "type");
        q.titleEn = str(member(v, "title"), "en");
        q.titleJa = str(member(v, "title"), "ja");
        q.values = strings(member(v, "values"));
        auto def = member(v, "default");
        if (def.isString()) q.defaults = {std::string(def.getString())};
        else q.defaults = strings(def);
        q.example = str(v, "example");
        q.target = str(v, "target");
        q.noteEn = str(member(v, "note"), "en");
        q.noteJa = str(member(v, "note"), "ja");
        if (std::string source = str(v, "source"); !source.empty()) {
            q.sourceUrl = str(member(sources, source.c_str()), "url");
            q.sourceNote = str(member(sources, source.c_str()), "note");
        }
        if ((q.type == "choice" || q.type == "choices") && valuesAreMembersOf(q.values, targets)) q.role = "targets";
        else if (q.type == "choice" && valuesAreMembersOf(q.values, scopes)) q.role = "scope";
        else if ((q.type == "choice" || q.type == "choices") && !q.values.empty() &&
                 std::all_of(q.values.begin(), q.values.end(), [&](const std::string& a) { return archs.count(a) != 0; }))
            q.role = "archs";
        for (const auto& value : q.values) {
            std::string title = q.role == "targets" ? str(member(targets, value.c_str()), "title") : std::string();
            q.valueTitles.push_back(title.empty() ? value : title);
        }
        out.push_back(std::move(q));
    }
    return out;
}

// ---- writing TypeScript

/// A string literal of TypeScript, UTF-8 kept as it is.
std::string tsString(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        switch (c) {
            case '"': out += "\\\""; break;
            case '\\': out += "\\\\"; break;
            case '\n': out += "\\n"; break;
            case '\r': out += "\\r"; break;
            case '\t': out += "\\t"; break;
            default:
                if (c < 0x20) {
                    char buf[8];
                    snprintf(buf, sizeof buf, "\\x%02x", c);
                    out += buf;
                } else {
                    out += char(c);
                }
        }
    }
    return out + "\"";
}

/// An identifier from words: "VST3 Presets" -> "VST3Presets", "vst3" -> "Vst3".
std::string pascal(const std::string& s) {
    std::string out;
    bool start = true;
    for (unsigned char c : s) {
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!alnum) {
            start = true;
            continue;
        }
        out += start && c >= 'a' && c <= 'z' ? char(c - 'a' + 'A') : char(c);
        start = false;
    }
    if (out.empty()) out = "Item";
    if (out[0] >= '0' && out[0] <= '9') out = "F" + out;
    return out;
}

/// A constant's name: "vst3" -> "VST3", "factoryPresets" -> "FACTORY_PRESETS".
std::string constant(const std::string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        unsigned char c = s[i];
        bool alnum = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9');
        if (!alnum) {
            if (!out.empty() && out.back() != '_') out += '_';
            continue;
        }
        if (c >= 'A' && c <= 'Z' && i > 0 && s[i - 1] >= 'a' && s[i - 1] <= 'z' && out.back() != '_') out += '_';
        out += char(c >= 'a' && c <= 'z' ? c - 'a' + 'A' : c);
    }
    while (!out.empty() && out.back() == '_') out.pop_back();
    if (out.empty() || (out[0] >= '0' && out[0] <= '9')) out = "P_" + out;
    return out;
}

/// The columns a text takes: a character of ASCII one, any other two (as Japanese does in a monospaced font).
size_t columns(const std::string& s) {
    size_t n = 0;
    for (unsigned char c : s)
        if (c < 0x80) n += 1;
        else if ((c & 0xC0) != 0x80) n += 2;
    return n;
}

/// Comment lines for a text, wrapped at 116 columns, the first starting with `lead`, the others with `more`. A word of
/// non-ASCII text (Japanese has no spaces) fills the line and goes on in the next, cut between characters; a word
/// of ASCII (a URL, a path) is not cut.
void comment(std::string& out, const std::string& text, const std::string& lead = "// ", const std::string& more = "// ") {
    const size_t width = 116;
    std::string line = lead;
    bool empty = true;
    auto flush = [&] {
        out += line + "\n";
        line = more;
        empty = true;
    };
    std::istringstream words(commentText(text));
    std::string word;
    while (words >> word) {
        bool cuttable = std::any_of(word.begin(), word.end(), [](char c) { return static_cast<unsigned char>(c) >= 0x80; });
        if (!cuttable) {
            if (!empty && columns(line) + 1 + columns(word) > width) flush();
            line += (empty ? "" : " ") + word;
            empty = false;
            continue;
        }
        if (!empty) {
            if (columns(line) + 2 >= width) flush();
            else line += " ";
        }
        // Character by character: a lead byte with its continuation bytes.
        for (size_t i = 0; i < word.size();) {
            size_t len = 1;
            while (i + len < word.size() && (static_cast<unsigned char>(word[i + len]) & 0xC0) == 0x80) ++len;
            std::string ch = word.substr(i, len);
            if (columns(line) + columns(ch) > width) flush();
            line += ch;
            empty = false;
            i += len;
        }
    }
    if (!empty) out += line + "\n";
}

/// A documentation comment (/** ... */), closed on its last line and not by its text.
void doc(std::string& out, const std::string& text) {
    std::string c;
    comment(c, replaceAll(text, "*/", "* /"), "/** ", " *  ");
    c.pop_back();
    out += c + " */\n";
}

// ---- folders

const char* const kStandardDirectories[] = {
    "TARGETDIR",       "ProgramFiles64Folder", "ProgramFilesFolder", "CommonFiles64Folder", "CommonFilesFolder",
    "CommonAppDataFolder", "LocalAppDataFolder", "AppDataFolder",     "ProgramMenuFolder",   "StartMenuFolder",
    "StartupFolder",   "DesktopFolder",        "PersonalFolder",     "FavoritesFolder",     "MyPicturesFolder",
    "SendToFolder",    "TemplateFolder",       "AdminToolsFolder",   "FontsFolder",         "System64Folder",
    "SystemFolder",    "System16Folder",       "WindowsFolder",      "WindowsVolume",       "TempFolder",
    "NetHoodFolder",   "PrintHoodFolder",      "RecentFolder"};

/// The folders below the profile: a component there needs a key path in HKCU (ICE38).
bool isProfileFolder(const std::string& standard) {
    return standard == "LocalAppDataFolder" || standard == "AppDataFolder" || standard == "ProgramMenuFolder" ||
           standard == "StartMenuFolder" || standard == "StartupFolder" || standard == "DesktopFolder" ||
           standard == "PersonalFolder" || standard == "FavoritesFolder" || standard == "MyPicturesFolder" ||
           standard == "SendToFolder" || standard == "TemplateFolder" || standard == "NetHoodFolder" ||
           standard == "PrintHoodFolder" || standard == "RecentFolder";
}

struct Location {
    std::string parent;              // a StandardDirectory, a MacFolder in a practice for macOS, a LinuxFolder in one for Linux
    std::vector<std::string> names;  // the folders below it
};

/// A location as the user reads it: CommonFiles64Folder\VST3 on Windows; on macOS the path, /Library/Audio/Plug-Ins/VST3
/// (~/Library/... for a package per user, which the installer puts below the home folder), and on Linux /usr/lib/vst3.
std::string describe(const Location& l, bool perUser = false) {
    if (const auto* mac = pkg::findMacFolder(l.parent)) {
        std::string s = mac->path;
        if (perUser && startsWith(s, "/Library")) s = "~" + s;
        for (const auto& n : l.names) s += "/" + n;
        return s;
    }
    if (const auto* folder = linuxpkg::findLinuxFolder(l.parent)) {
        std::string s = folder->path;
        for (const auto& n : l.names) s += "/" + n;
        return s;
    }
    std::string s = l.parent;
    for (const auto& n : l.names) s += "\\" + n;
    return s;
}

/// A folder the user entered as a Windows path, below a standard folder: "%CommonProgramFiles%\Avid\Audio\Plug-Ins",
/// "C:\Program Files\Common Files\Avid\Audio\Plug-Ins" or "CommonFiles64Folder\Avid\Audio\Plug-Ins". The standard
/// folder is resolved on the PC that installs the package, wherever Windows is there.
std::optional<Location> parseFolder(std::string s, std::string& error) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '"')) s.erase(0, 1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '"' || s.back() == '\\' || s.back() == '/')) s.pop_back();
    for (char& c : s)
        if (c == '/') c = '\\';
    static const std::vector<std::pair<std::string, std::string>> prefixes = {
        {"%commonprogramfiles(x86)%", "CommonFilesFolder"},
        {"%commonprogramw6432%", "CommonFiles64Folder"},
        {"%commonprogramfiles%", "CommonFiles64Folder"},
        {"%programfiles(x86)%", "ProgramFilesFolder"},
        {"%programw6432%", "ProgramFiles64Folder"},
        {"%programfiles%", "ProgramFiles64Folder"},
        {"%programdata%", "CommonAppDataFolder"},
        {"%allusersprofile%", "CommonAppDataFolder"},
        {"%localappdata%", "LocalAppDataFolder"},
        {"%appdata%", "AppDataFolder"},
        {"c:\\program files (x86)\\common files", "CommonFilesFolder"},
        {"c:\\program files\\common files", "CommonFiles64Folder"},
        {"c:\\program files (x86)", "ProgramFilesFolder"},
        {"c:\\program files", "ProgramFiles64Folder"},
        {"c:\\programdata", "CommonAppDataFolder"},
    };
    std::string lower = toLowerAscii(s);
    Location l;
    size_t rest = std::string::npos;
    auto at = [&](size_t n) { return n == lower.size() || lower[n] == '\\'; };
    for (const auto& [prefix, standard] : prefixes)
        if (startsWith(lower, prefix) && at(prefix.size())) {
            l.parent = standard;
            rest = prefix.size();
            break;
        }
    if (l.parent.empty()) {
        // A standard folder by its name, alone or in brackets: CommonFiles64Folder\... or [CommonFiles64Folder]\...
        std::string head = lower.substr(0, lower.find('\\'));
        if (head.size() > 2 && head.front() == '[' && head.back() == ']') head = head.substr(1, head.size() - 2);
        for (const char* d : kStandardDirectories)
            if (toLowerAscii(d) == head && std::string(d) != "TARGETDIR") {
                l.parent = d;
                rest = lower.find('\\') == std::string::npos ? lower.size() : lower.find('\\');
            }
    }
    if (l.parent.empty()) {
        error = "give it below a standard folder of Windows, such as %CommonProgramFiles%\\... or C:\\Program "
                "Files\\Common Files\\... (it is resolved on the PC that installs the package)";
        return std::nullopt;
    }
    for (const auto& part : split(s.substr(rest), '\\')) {
        if (part.empty()) continue;
        if (part == "." || part == ".." || part.find_first_of(":*?\"<>|") != std::string::npos) {
            error = "\"" + part + "\" is not a folder name";
            return std::nullopt;
        }
        l.names.push_back(part);
    }
    return l;
}

/// A folder the user entered as a macOS path, below a folder of macOS that Kompou knows (the MacFolder ids of
/// msi.d.ts): "/Library/Application Support/Avid/Audio/Plug-Ins" or "MacAAXFolder/...". The deepest folder that
/// contains it is the parent: MacAAXFolder here, MacApplicationSupportFolder for "/Library/Application Support/Other".
std::optional<Location> parseMacFolder(std::string s, std::string& error) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '"')) s.erase(0, 1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '"' || s.back() == '/')) s.pop_back();
    Location l;
    size_t rest = std::string::npos;
    if (startsWith(s, "~")) {
        error = "give it as for the whole computer, /Library/... (a package for one user installs it below the home "
                "folder, ~/Library/...)";
        return std::nullopt;
    }
    if (startsWith(s, "/")) {
        // The longest path of a folder that contains it; names of macOS folders compared without case, as the
        // file system of a Mac does by default.
        std::string lower = toLowerAscii(s);
        size_t best = 0;
        for (const auto& f : pkg::macFolders()) {
            std::string path = toLowerAscii(f.path);
            if (path.size() > best && startsWith(lower, path) && (lower.size() == path.size() || lower[path.size()] == '/')) {
                best = path.size();
                l.parent = f.id;
                rest = path.size();
            }
        }
    } else {
        std::string head = s.substr(0, s.find('/'));
        if (pkg::findMacFolder(head)) {
            l.parent = head;
            rest = head.size();
        }
    }
    if (l.parent.empty()) {
        error = "give it below a folder of macOS that Kompou knows, such as /Library/Application Support/... or "
                "/Library/Audio/Plug-Ins/... (docs/macos.md#folders)";
        return std::nullopt;
    }
    for (const auto& part : split(s.substr(rest), '/')) {
        if (part.empty()) continue;
        if (part == "." || part == ".." || part.find(':') != std::string::npos) {
            error = "\"" + part + "\" is not a folder name";
            return std::nullopt;
        }
        l.names.push_back(part);
    }
    return l;
}

/// A folder the user entered as a Linux path, below a folder of Linux that Kompou knows (the LinuxFolder ids of msi.d.ts):
/// "/usr/lib/vst3/Example" or "LinuxVST3Folder/Example". The deepest folder that contains it is the parent.
std::optional<Location> parseLinuxFolder(std::string s, std::string& error) {
    while (!s.empty() && (s.front() == ' ' || s.front() == '"')) s.erase(0, 1);
    while (!s.empty() && (s.back() == ' ' || s.back() == '"' || s.back() == '/')) s.pop_back();
    Location l;
    size_t rest = 0;
    for (const auto& f : linuxpkg::linuxFolders())
        for (const std::string& prefix : {std::string(f.path), std::string(f.id)})
            if (prefix.size() > rest && startsWith(s, prefix) && (s.size() == prefix.size() || s[prefix.size()] == '/')) {
                rest = prefix.size();
                l.parent = f.id;
            }
    if (l.parent.empty()) {
        error = "give it below a folder of Linux that Kompou knows, such as /opt/... or /usr/lib/... (docs/linux.md#folders)";
        return std::nullopt;
    }
    for (const auto& part : split(s.substr(rest), '/')) {
        if (part.empty()) continue;
        if (part == "." || part == "..") {
            error = "\"" + part + "\" is not a folder name";
            return std::nullopt;
        }
        l.names.push_back(part);
    }
    return l;
}

/// A folder of a `folder` parameter: a Windows path, or a path of the practice's platform.
std::optional<Location> parseFolderOf(const std::string& platform, const std::string& s, std::string& error) {
    return platform == "macos" ? parseMacFolder(s, error) : platform == "linux" ? parseLinuxFolder(s, error) : parseFolder(s, error);
}

/// The id of a folder from its name: "VST3 Presets" -> "VST3PresetsFolder"; "SubFolder" for a name without ASCII
/// letters or digits.
std::string folderId(const std::string& name) {
    bool ascii = std::any_of(name.begin(), name.end(), [](char c) { return std::isalnum(static_cast<unsigned char>(c)) != 0; });
    return ascii ? pascal(name) + "Folder" : "SubFolder";
}

/// The rows of the Directory table the definition gives, a folder once however many artifacts go into it.
struct Directories {
    struct Row {
        std::string id, parent, name, standard;  // standard: the StandardDirectory it is below
    };
    std::vector<Row> rows;

    std::string standardOf(const std::string& id) const {
        for (const auto& r : rows)
            if (r.id == id) return r.standard;
        return id;  // a StandardDirectory itself
    }

    std::string add(const std::string& parent, const std::string& name, const std::string& preferredId) {
        for (const auto& r : rows)
            if (r.parent == parent && toLowerAscii(r.name) == toLowerAscii(name)) return r.id;
        std::string id = preferredId;
        for (int n = 2; std::any_of(rows.begin(), rows.end(), [&](const Row& r) { return r.id == id; }); ++n)
            id = preferredId + std::to_string(n);
        rows.push_back({id, parent, name, standardOf(parent)});
        return id;
    }

    /// The folders of a location; the last gets `lastId`. Returns the id of the folder (the standard one if none).
    std::string chain(const Location& l, const std::string& lastId) {
        std::string parent = l.parent;
        for (size_t i = 0; i < l.names.size(); ++i)
            parent = add(parent, l.names[i], i + 1 == l.names.size() ? lastId : folderId(l.names[i]));
        return parent;
    }
};

// ---- the generator

struct Fact {
    std::string text, url;
};

struct Generator {
    const ValueView& p;
    const std::map<std::string, std::string>& answers;
    std::string lang;
    std::vector<std::string> errors;

    std::vector<Question> questions;
    std::map<std::string, std::string> single;               // name, choice, folder
    std::map<std::string, std::vector<std::string>> multi;   // choices
    std::vector<std::string> chosenTargets;
    std::string scope = "perMachine";
    std::string platform = "windows";  // of the practice's targets: "macos" gives a definition for --target pkg / dmg, "linux" for deb / rpm
    std::vector<std::string> archs;
    std::string replaceChars, replaceWith = "_";

    Generator(const ValueView& practice, const std::map<std::string, std::string>& a, std::string l)
        : p(practice), answers(a), lang(l == "ja" ? "ja" : "en") {}

    bool ja() const { return lang == "ja"; }
    bool mac() const { return platform == "macos"; }
    bool linux_() const { return platform == "linux"; }
    const char* pick(const char* en, const char* jaText) const { return ja() ? jaText : en; }

    std::string text(const ValueView& v) const {
        std::string t = str(v, lang.c_str());
        return t.empty() ? str(v, "en") : t;
    }

    std::optional<Fact> fact(const std::string& id) const {
        auto facts = member(p, "facts");
        for (uint32_t i = 0; facts.isArray() && i < facts.size(); ++i)
            if (str(facts[i], "id") == id) {
                auto source = member(member(p, "sources"), str(facts[i], "source").c_str());
                return Fact{text(facts[i]), str(source, "url")};
            }
        return std::nullopt;
    }

    void facts(std::string& out, const ValueView& ids, const std::string& indent = "") const {
        for (const auto& id : strings(ids))
            if (auto f = fact(id)) comment(out, f->text + (f->url.empty() ? "" : " (" + f->url + ")"), indent + "// - ", indent + "//   ");
    }

    /// A name for a folder or a file: folderNames' characters replaced.
    std::string safe(std::string s) const {
        for (char& c : s)
            if (replaceChars.find(c) != std::string::npos && !replaceWith.empty()) c = replaceWith[0];
        return s;
    }

    /// ${parameter} replaced by the answer (made safe for a folder name when `forFolder`); ${archFolder} kept.
    std::string expand(const std::string& s, bool forFolder) const {
        std::string out;
        for (size_t i = 0; i < s.size();) {
            if (s.compare(i, 2, "${") == 0) {
                size_t end = s.find('}', i);
                if (end != std::string::npos) {
                    std::string name = s.substr(i + 2, end - i - 2);
                    auto it = single.find(name);
                    if (it != single.end()) {
                        out += forFolder ? safe(it->second) : it->second;
                        i = end + 1;
                        continue;
                    }
                }
            }
            out += s[i++];
        }
        return out;
    }

    const Question* question(const std::string& id) const {
        for (const auto& q : questions)
            if (q.id == id) return &q;
        return nullptr;
    }

    std::string title(const Question& q) const { return ja() && !q.titleJa.empty() ? q.titleJa : q.titleEn; }

    void answer() {
        questions = questionsOf(p);
        platform = platformOf(p);
        for (const auto& [id, value] : answers)
            if (!question(id)) errors.push_back("the practice has no parameter " + id);
        // The targets first: a parameter for a target is asked only when that target is chosen.
        auto targets = member(p, "targets");
        auto chooser = std::find_if(questions.begin(), questions.end(), [](const Question& q) { return q.role == "targets"; });
        if (chooser != questions.end()) {
            resolve(*chooser);
            chosenTargets = chooser->type == "choice" ? std::vector<std::string>{single[chooser->id]} : multi[chooser->id];
        } else {
            for (const auto& [id, t] : members(targets))
                if (!member(t, "supported").isBool() || member(t, "supported").getBool()) chosenTargets.push_back(id);
        }
        for (const auto& q : questions) {
            if (q.role == "targets") continue;
            if (!q.target.empty() && !contains(chosenTargets, q.target)) continue;
            resolve(q);
            if (q.role == "scope" && single.count(q.id)) scope = single[q.id];
            if (q.role == "archs") archs = q.type == "choice" ? std::vector<std::string>{single[q.id]} : multi[q.id];
        }
        auto names = member(p, "folderNames");
        replaceChars = str(names, "replace");
        if (names.isObject() && names.hasObjectMember("with")) replaceWith = str(names, "with");
    }

    void resolve(const Question& q) {
        auto it = answers.find(q.id);
        bool given = it != answers.end();
        std::string value = given ? it->second : std::string();
        auto trim = [](std::string s) {
            while (!s.empty() && (s.front() == ' ' || s.front() == '\t')) s.erase(0, 1);
            while (!s.empty() && (s.back() == ' ' || s.back() == '\t')) s.pop_back();
            return s;
        };
        value = trim(value);
        std::string what = q.id + " (" + q.titleEn + ")";
        if (q.type == "name") {
            if (value.empty()) {
                errors.push_back("give " + what + (q.example.empty() ? std::string() : ", such as \"" + q.example + "\""));
                return;
            }
            single[q.id] = value;
        } else if (q.type == "folder") {
            if (value.empty()) {
                errors.push_back("give " + what + ": look it up in " + (q.sourceUrl.empty() ? "its SDK" : q.sourceUrl) +
                                 "; Kompou does not know it");
                return;
            }
            std::string error;
            if (!parseFolderOf(platform, value, error)) {
                errors.push_back(what + ": " + error);
                return;
            }
            single[q.id] = value;
        } else if (q.type == "choice") {
            if (!given || value.empty()) {
                if (q.defaults.empty()) {
                    errors.push_back("choose " + what + ": one of " + join(q.values, ", "));
                    return;
                }
                value = q.defaults.front();
            }
            if (!contains(q.values, value)) {
                errors.push_back(what + ": " + value + " is not one of " + join(q.values, ", "));
                return;
            }
            single[q.id] = value;
        } else if (q.type == "choices") {
            std::vector<std::string> list;
            if (!given) list = q.defaults;
            else
                for (const auto& v : split(value, ','))
                    if (auto t = trim(v); !t.empty() && !contains(list, t)) list.push_back(t);
            for (const auto& v : list)
                if (!contains(q.values, v)) errors.push_back(what + ": " + v + " is not one of " + join(q.values, ", "));
            if (list.empty()) errors.push_back("choose " + what + ": some of " + join(q.values, ", "));
            // In the practice's order.
            std::vector<std::string> ordered;
            for (const auto& v : q.values)
                if (contains(list, v)) ordered.push_back(v);
            multi[q.id] = ordered;
        }
    }

    /// Where `install` puts things for the scope; nullopt (with an error) if the practice gives no folder for it.
    std::optional<Location> location(const ValueView& install, const std::string& what) {
        auto l = member(install, scope.c_str());
        if (!l.isObject()) {
            std::vector<std::string> scopes;
            for (const auto& [s, v] : members(install)) scopes.push_back(s);
            errors.push_back(what + " is not installed " + (scope == "perUser" ? "per user" : "per machine") +
                             " in this practice (only " + join(scopes, ", ") + "): leave it out or choose another scope");
            return std::nullopt;
        }
        if (std::string param = str(l, "parameter"); !param.empty()) {
            auto it = single.find(param);
            if (it == single.end()) return std::nullopt;  // reported when it was answered
            std::string error;
            return parseFolderOf(platform, it->second, error);
        }
        Location out;
        out.parent = str(l, "parent");
        for (const auto& n : strings(member(l, "path"))) out.names.push_back(expand(n, true));
        return out;
    }

    Generated run(const std::string& file) {
        Generated g;
        answer();
        auto targets = member(p, "targets");
        for (const auto& t : chosenTargets) {
            auto target = member(targets, t.c_str());
            if (member(target, "supported").isBool() && !member(target, "supported").getBool())
                errors.push_back(str(target, "title") + (mac()      ? " cannot be installed by a macOS installer package"
                                                    : linux_() ? " cannot be installed by a Linux package"
                                                               : " cannot be installed by a Windows Installer package"));
        }
        if (!errors.empty()) {
            g.errors = errors;
            return g;
        }

        Directories dirs;
        std::string consts, sections, featureLines, spreadDirs, spreadComponents;
        bool needsImport = false, profile = false;
        std::string productName = expand(str(member(p, "product"), "name"), false);
        std::string manufacturer = expand(str(member(p, "product"), "manufacturer"), false);
        if (productName.empty()) productName = "My Product";
        if (manufacturer.empty()) manufacturer = "My Company";
        // macOS: the reverse-DNS prefix of the packages (macos.pkg.identifier), which a practice for macOS gives.
        std::string identifier = expand(str(member(p, "product"), "identifier"), false);
        if (mac() && identifier.empty())
            errors.push_back("the practice gives no package identifier (product.identifier), which a macOS package needs");
        else if (mac() && !pkg::isReverseDnsIdentifier(identifier))
            errors.push_back("the package identifier \"" + identifier + "\" is not a reverse-DNS name: use two or more parts "
                             "of letters, digits and -, separated by ., such as com.example.synth");
        // Linux: what the `linux` section needs, which a practice for Linux gives, and the processor of the package.
        auto product = [&](const char* key) { return expand(str(member(p, "product"), key), false); };
        std::string packageName = product("packageName"), maintainer = product("maintainer"), license = product("license"), arch;
        if (linux_()) {
            if (packageName.empty() || maintainer.empty() || license.empty())
                errors.push_back("the practice does not give product.packageName, product.maintainer and product.license, which Linux packages need");
            else {
                if (!linuxpkg::isPackageName(packageName))
                    errors.push_back("\"" + packageName + "\" is not a package name: use two or more lowercase letters, digits, +, - and ., "
                                     "with a letter or digit first, such as example-synth");
                if (!linuxpkg::isMaintainer(maintainer))
                    errors.push_back("\"" + maintainer + "\" is not a maintainer: give a name and an address, such as "
                                     "Example, Inc. <support@example.com>");
            }
            if (scope == "perUser") errors.push_back("a Linux package installs for the whole computer, not per user");
            if (!archs.empty()) arch = archs.front();
            if (archs.size() > 1 || (!arch.empty() && arch != "x64" && arch != "arm64" && arch != "x86"))
                errors.push_back("a Linux package is for one processor: x64, arm64 or x86, not " + join(archs, ", "));
        }

        // A component in the profile gets a value under HKCU as its key path (ICE38): userKeyPaths().
        auto keyPaths = [&](const std::string& dirId, const std::string& components) {
            if (!isProfileFolder(dirs.standardOf(dirId))) return components;
            profile = true;
            return "userKeyPaths(" + components + ")";
        };
        // One component of its own: as a member, or spread through userKeyPaths() in the profile.
        auto oneComponent = [&](const std::string& dirId, const std::string& id, const std::string& spec) {
            if (!isProfileFolder(dirs.standardOf(dirId))) return "    " + id + ": " + spec + ",\n";
            return "    ..." + keyPaths(dirId, "{ " + id + ": " + spec + " }") + ",\n";
        };

        for (const auto& t : chosenTargets) {
            auto target = member(targets, t.c_str());
            std::string title = str(target, "title");
            auto loc = location(member(target, "install"), title);
            if (!loc) continue;
            auto artifact = member(target, "artifact");
            std::string kind = str(artifact, "kind"), name = expand(str(artifact, "name"), true);
            std::string feature = pascal(t), base = pascal(t);
            featureLines += "    " + feature + ": { title: " + tsString(title) + " },\n";

            std::string folderId = dirs.chain(*loc, base + "Folder");
            std::string constName = constant(t) + (kind == "bundle" ? "_BUNDLE" : "_FILE");
            sections += "\n// ---- " + commentText(title + ": " + describe(*loc, scope == "perUser") + (mac() || linux_() ? "/" : "\\") + name) + "\n";
            facts(sections, member(target, "facts"));
            for (const auto& r : strings(member(target, "requires"))) {
                if (auto f = fact(r)) comment(sections, std::string(pick("Before the build: ", "ビルドの前に: ")) + f->text, "// ! ", "//   ");
            }

            // What the build makes: the constant at the top.
            std::string what;
            if (kind == "bundle") {
                what = std::string(pick("the bundle (a folder) ", "バンドル（フォルダー）")) + name;
                std::string binary = str(artifact, "binary");
                auto archFolders = member(artifact, "archFolders");
                if (!binary.empty() && archFolders.isObject()) {
                    std::vector<std::string> inside;
                    for (const auto& a : archs.empty() ? std::vector<std::string>{} : archs) {
                        std::string folder = str(archFolders, a.c_str());
                        if (folder.empty()) continue;
                        inside.push_back(replaceAll(expand(binary, true), "${archFolder}", folder) + " (" + a + ")");
                    }
                    if (!inside.empty()) what += pick(", with ", "。中に ") + join(inside, ", ");
                }
            } else {
                what = std::string(pick("the file ", "ファイル ")) + name;
            }
            doc(consts, title + ": " + what + pick(".", "。"));
            consts += "const " + constName + " = " + tsString("build/" + name) + ";\n";

            if (kind == "bundle") {
                needsImport = true;
                std::string bundleId = dirs.add(folderId, name, base + "Bundle");
                // Files of the bundle with attributes of their own each come from an importDirectory of their own.
                std::vector<std::pair<std::string, std::vector<std::string>>> attributed;
                for (const auto& [bundleFile, attrs] : members(member(artifact, "attributes"))) {
                    attributed.emplace_back(bundleFile, strings(attrs));
                    // They become keys of the definition: only those of practice.schema.json.
                    for (const auto& a : attributed.back().second)
                        if (a != "readOnly" && a != "hidden" && a != "system")
                            errors.push_back("the practice gives " + commentText(bundleFile) + " the attribute \"" + commentText(a) +
                                             "\": it can be readOnly, hidden or system");
                }
                std::string var = pascal(t);
                var[0] = char(std::tolower(static_cast<unsigned char>(var[0])));
                std::string exclude;
                for (const auto& [bundleFile, attrs] : attributed) exclude += (exclude.empty() ? "" : ", ") + tsString(bundleFile);
                sections += "const " + var + " = importDirectory(" + constName + ", { directory: " + tsString(bundleId) +
                            ", feature: " + tsString(feature) + ", prefix: " + tsString(base) +
                            (exclude.empty() ? "" : ", exclude: [" + exclude + "]") + " });\n";
                spreadDirs += "    ..." + var + ".directories,\n";
                spreadComponents += "    ..." + keyPaths(bundleId, var + ".components") + ",\n";
                int n = 0;
                for (const auto& [bundleFile, attrs] : attributed) {
                    std::string v = var + "File" + std::to_string(++n), flags;
                    for (const auto& a : attrs) flags += (flags.empty() ? "" : ", ") + a + ": true";
                    sections += "// " + commentText(bundleFile + pick(", if the bundle has it: ", "（バンドルにあれば）: ") + join(attrs, ", ")) + "\n";
                    sections += "const " + v + " = importDirectory(" + constName + ", { directory: " + tsString(bundleId) +
                                ", feature: " + tsString(feature) + ", prefix: " + tsString(base + "File" + std::to_string(n)) +
                                ", include: [" + tsString(bundleFile) + "], file: { " + flags + " } });\n";
                    spreadDirs += "    ..." + v + ".directories,\n";
                    spreadComponents += "    ..." + keyPaths(bundleId, v + ".components") + ",\n";
                }
            } else {
                spreadComponents += oneComponent(folderId, pascal(t), "{ directory: " + tsString(folderId) + ", feature: " +
                                                 tsString(feature) + ", file: { source: " + constName + ", name: " +
                                                 tsString(name) + " } }");
            }
        }

        // Content that goes with the targets (presets, ...): installed when its constant names a folder.
        for (const auto& [id, c] : members(member(p, "content"))) {
            auto forTargets = strings(member(c, "for"));
            std::string feature;
            for (const auto& t : chosenTargets)
                if (forTargets.empty() || contains(forTargets, t)) {
                    feature = pascal(t);
                    break;
                }
            if (feature.empty()) continue;
            std::string title = text(member(c, "title"));
            auto l = member(member(c, "install"), scope.c_str());
            if (!l.isObject()) continue;  // not for this scope: nothing to install
            Location loc;
            loc.parent = str(l, "parent");
            for (const auto& n : strings(member(l, "path"))) loc.names.push_back(expand(n, true));
            std::string folderId = dirs.chain(loc, pascal(id) + "Folder");
            std::string constName = constant(id), var = pascal(id);
            var[0] = char(std::tolower(static_cast<unsigned char>(var[0])));
            doc(consts, title + pick(": a folder of them, installed as it is; undefined installs none.",
                                     ": それを入れたフォルダー。そのまま入る。undefined なら入れない。"));
            consts += "const " + constName + ": string | undefined = undefined;\n";
            sections += "\n// ---- " + commentText(title + ": " + describe(loc, scope == "perUser")) + "\n";
            facts(sections, member(c, "facts"));
            needsImport = true;
            sections += "const " + var + " = " + constName + " === undefined ? { directories: {}, components: {} }\n" +
                        "  : importDirectory(" + constName + ", { directory: " + tsString(folderId) + ", feature: " +
                        tsString(feature) + ", prefix: " + tsString(pascal(id)) + " });\n";
            spreadDirs += "    ..." + var + ".directories,\n";
            spreadComponents += "    ..." + keyPaths(folderId, var + ".components") + ",\n";
        }
        if (!errors.empty()) {
            g.errors = errors;
            return g;
        }

        // ---- the file
        std::string out;
        out += std::string("import { defineProduct") + (needsImport ? ", importDirectory" : "") + " } from \"kompou\";\n\n";
        std::string practiceTitle = text(member(p, "title"));
        comment(out, productName + pick(", installed as the practice \"", " を、プラクティス「") + str(p, "id") +
                         pick("\" says: ", "」に沿ってインストールする: ") + practiceTitle + pick(".", "。"));
        comment(out, std::string(pick("Made by Kompou from ", "Kompou が ")) + fs::u8path(file).filename().u8string() +
                         pick(" (checked on ", "（確認日 ") + str(p, "checkedOn") +
                         pick("). Each part comes with the facts it follows and their sources: read them again before a "
                              "release.",
                              "）から作った。各部分に、従っている事実とその出典を添えた。リリースの前に読み直すこと。"));
        out += "//\n";
        std::vector<std::string> given;
        for (const auto& q : questions) {
            if (single.count(q.id)) given.push_back(q.id + "=" + single[q.id]);
            else if (multi.count(q.id)) given.push_back(q.id + "=" + join(multi[q.id], ","));
        }
        comment(out, std::string(pick("Answers: ", "答え: ")) + join(given, "; "));
        out += "//\n";
        comment(out, pick("Put what your build makes where the paths below say (relative to this file), then:",
                          "ビルドで作ったものを下のパス（このファイルからの相対パス）に置いてから:"));
        if (mac()) {
            out += std::string("//   kompou build installer.ts --target pkg   ") +
                   pick("(an installer package, installer.pkg)", "（インストーラーパッケージ installer.pkg）") + "\n";
            out += std::string("//   kompou build installer.ts --target dmg   ") +
                   pick("(the package in a disk image, installer.dmg)", "（パッケージを入れたディスクイメージ installer.dmg）") + "\n";
            comment(out, pick("Sign and notarize with --signing (docs/signing.md#macos-packages). This definition is for "
                              "macOS: its folders are macOS folders, so it does not build a .msi.",
                              "署名と公証は --signing で行う（docs/signing.md#macos-packages）。この定義は macOS 用で、フォルダーは "
                              "macOS のフォルダーなので、.msi はビルドできない。"));
        } else if (linux_()) {
            out += std::string("//   kompou build installer.ts --target deb   ") +
                   pick("(for Debian and Ubuntu, installer.deb)", "（Debian と Ubuntu 用の installer.deb）") + "\n";
            out += std::string("//   kompou build installer.ts --target rpm   ") +
                   pick("(for Fedora, RHEL and openSUSE, installer.rpm)", "（Fedora、RHEL、openSUSE 用の installer.rpm）") + "\n";
            comment(out, pick("This definition is for Linux: its folders are Linux folders, so it does not build a .msi. A package "
                              "has every format below; docs/linux.md describes the packages.",
                              "この定義は Linux 用で、フォルダーは Linux のフォルダーなので、.msi はビルドできない。パッケージには下の"
                              "すべての形式が入る。パッケージの説明は docs/linux.md。"));
        } else {
            out += "//   kompou build installer.ts --validate\n";
        }
        auto scopeFacts = member(member(member(p, "scopes"), scope.c_str()), "facts");
        if (strings(scopeFacts).size()) {
            out += "//\n";
            comment(out, std::string(scope == "perUser" ? pick("Per user:", "ユーザーごと:") : pick("Per machine:", "マシン全体:")));
            facts(out, scopeFacts);
        }

        out += "\n// ---- " + std::string(pick("What your build makes", "ビルドで作るもの")) + "\n" + consts;
        if (profile) {
            out += "\n// ---- " + std::string(pick("Key paths in the user's profile", "ユーザーのプロファイルのキーパス")) + "\n";
            comment(out, pick("Each component in the user's profile has a value under HKEY_CURRENT_USER as its key path, "
                              "not a file (ICE38).",
                              "ユーザーのプロファイルにある各コンポーネントは、ファイルではなく HKEY_CURRENT_USER の値をキーパスにする（ICE38）。"));
            out += "const USER_KEY = " + tsString("Software\\" + manufacturer + "\\" + productName + "\\Components") + ";\n";
            out += "function userKeyPaths<const C extends object>(components: { [id: string]: C }) {\n";
            out += "  const out: { [id: string]: C & { registry: { root: \"HKCU\"; key: string; name: string; value: string; "
                   "keyPath: true }[] } } = {};\n";
            out += "  for (const [id, c] of Object.entries(components))\n";
            out += "    out[id] = { ...c, registry: [{ root: \"HKCU\", key: USER_KEY, name: id, value: \"1\", keyPath: true }] };\n";
            out += "  return out;\n}\n";
        }
        out += sections;

        // Dependencies: the strategies of the knowledge file that suit this kind of product.
        for (const auto& [id, d] : members(member(p, "dependencies"))) {
            out += "\n// ---- " + commentText(id + " (" + str(d, "knowledge") + ")") + "\n";
            facts(out, member(d, "facts"));
            auto use = strings(member(d, "use")), avoid = strings(member(d, "avoid"));
            if (!use.empty()) comment(out, std::string(pick("Use: ", "使う: ")) + join(use, ", "), "// ", "//   ");
            if (!avoid.empty()) comment(out, std::string(pick("Avoid: ", "避ける: ")) + join(avoid, ", "), "// ", "//   ");
        }

        // What to check before shipping: Kompou does not check the build against the practice yet.
        std::vector<std::string> checks;
        auto list = member(p, "checks");
        for (uint32_t i = 0; list.isArray() && i < list.size(); ++i) {
            auto ts = strings(member(list[i], "targets"));
            if (!ts.empty() && std::none_of(ts.begin(), ts.end(), [&](const std::string& t) { return contains(chosenTargets, t); }))
                continue;
            checks.push_back(text(list[i]));
        }
        if (!checks.empty()) {
            out += "\n// ---- " + std::string(pick("Before you ship", "出荷の前に")) + "\n";
            for (const auto& c : checks) comment(out, c, "// - ", "//   ");
        }

        out += "\nexport default defineProduct({\n  product: {\n";
        out += "    name: " + tsString(productName) + ",\n";
        out += "    manufacturer: " + tsString(manufacturer) + ",\n";
        out += "    version: \"1.0.0\",\n";
        out += "    upgradeCode: " + tsString(formatGuid(uuidV4())) + ", " +
               (mac()      ? pick("// a .msi of the product uses it; a .pkg does not", "// 製品の .msi が使う。.pkg は使わない")
                : linux_() ? pick("// a .msi of the product uses it; a .deb and an .rpm do not", "// 製品の .msi が使う。.deb と .rpm は使わない")
                           : pick("// keep this GUID forever: it ties versions together", "// この GUID は変えない: 版どうしをつなぐもの")) +
               "\n";
        if (!arch.empty()) out += "    platform: " + tsString(arch) + ", " + pick("// the processor of the package", "// パッケージのプロセッサー") + "\n";
        out += "    scope: " + tsString(scope) + ",\n  },\n";
        out += "  directories: {\n";
        for (const auto& r : dirs.rows)
            out += "    " + r.id + ": { parent: " + tsString(r.parent) + ", name: " + tsString(r.name) + " },\n";
        out += spreadDirs + "  },\n";
        out += "  features: {\n" + featureLines + "  },\n";
        out += "  components: {\n" + spreadComponents + "  },\n";
        if (mac())
            out += "  macos: {\n    pkg: { identifier: " + tsString(identifier) + " }, " +
                   pick("// never change it after a release: macOS keeps the receipts under it",
                        "// リリース後は変えない: macOS はこの名前でレシートを残す") +
                   "\n  },\n";
        if (linux_()) {
            out += "  linux: {\n    packageName: " + tsString(packageName) + ", " +
                   pick("// never change it after a release: a package with another name does not replace this one",
                        "// リリース後は変えない: 別の名前のパッケージはこれを置き換えない") + "\n";
            out += "    maintainer: " + tsString(maintainer) + ",\n";
            out += "    deb: {\n      " +
                   std::string(pick("// The packages with the libraries that your code loads (docs/linux.md#in-a-deb), for example:",
                                    "// コードが読み込むライブラリのあるパッケージ（docs/linux.md#in-a-deb）。例:")) +
                   "\n      // depends: [\"libc6 (>= 2.35)\", \"libstdc++6 (>= 12)\"],\n    },\n";
            out += "    rpm: { license: " + tsString(license) + " },\n  },\n";
        }
        out += "});\n";
        g.installerTs = out;
        return g;
    }
};

} // namespace

Form readForm(const std::string& file) {
    Form f;
    f.path = file;
    choc::value::Value v;
    if (!readJson(file, v, f.error)) return f;
    f.id = str(v, "id");
    f.titleEn = str(member(v, "title"), "en");
    f.titleJa = str(member(v, "title"), "ja");
    f.summaryEn = str(member(v, "summary"), "en");
    f.summaryJa = str(member(v, "summary"), "ja");
    f.checkedOn = str(v, "checkedOn");
    f.platform = platformOf(v);
    f.platformName = platformName(f.platform);
    f.questions = questionsOf(v);
    for (const auto& [id, t] : members(member(v, "targets"))) {
        auto supported = member(t, "supported");
        if (!supported.isBool() || supported.getBool()) continue;
        std::string platform = str(t, "platform");
        f.unsupported.push_back({id, str(t, "title"), platform, platformName(platform)});
    }
    return f;
}

std::string toJson(const Form& f) {
    JsonWriter w;
    w.beginObject();
    if (!f.error.empty()) {
        w.field("error", f.error);
        w.endObject();
        return w.str();
    }
    w.field("id", f.id);
    w.key("title").beginObject().field("en", f.titleEn).field("ja", f.titleJa).endObject();
    w.key("summary").beginObject().field("en", f.summaryEn).field("ja", f.summaryJa).endObject();
    w.field("checkedOn", f.checkedOn);
    w.field("path", f.path);
    w.field("platform", f.platform).field("platformName", f.platformName);
    w.key("unsupported").beginArray();
    for (const auto& u : f.unsupported)
        w.beginObject().field("id", u.id).field("title", u.title).field("platform", u.platform).field("platformName", u.platformName).endObject();
    w.endArray();
    w.key("questions").beginArray();
    for (const auto& q : f.questions) {
        w.beginObject();
        w.field("id", q.id).field("type", q.type).field("role", q.role);
        w.key("title").beginObject().field("en", q.titleEn).field("ja", q.titleJa).endObject();
        w.key("values").beginArray();
        for (size_t i = 0; i < q.values.size(); ++i)
            w.beginObject().field("value", q.values[i]).field("title", q.valueTitles[i]).endObject();
        w.endArray();
        w.key("defaults").beginArray();
        for (const auto& d : q.defaults) w.value(d);
        w.endArray();
        w.field("example", q.example).field("target", q.target).field("sourceUrl", q.sourceUrl).field("sourceNote", q.sourceNote);
        w.key("note").beginObject().field("en", q.noteEn).field("ja", q.noteJa).endObject();
        w.endObject();
    }
    w.endArray();
    w.endObject();
    return w.str();
}

std::string findPractice(const std::string& idOrFile, std::string& error) {
    std::error_code ec;
    fs::path p = fs::u8path(idOrFile);
    if (endsWith(toLowerAscii(idOrFile), ".json") || idOrFile.find_first_of("/\\") != std::string::npos) {
        if (fs::is_regular_file(p, ec)) return fs::absolute(p, ec).lexically_normal().u8string();
        error = "there is no practice file " + idOrFile;
        return {};
    }
    auto c = load();
    for (const auto& pr : c.practices)
        if (pr.id == idOrFile && pr.hiddenBy.empty()) return pr.path;
    std::vector<std::string> ids;
    for (const auto& pr : c.practices)
        if (pr.hiddenBy.empty()) ids.push_back(pr.id);
    error = "there is no practice " + idOrFile + (ids.empty() ? " (Kompou found none)" : " (there are " + join(ids, ", ") + ")");
    return {};
}

Generated generate(const std::string& practiceFile, const std::map<std::string, std::string>& answers,
                   const std::string& lang) {
    choc::value::Value v;
    std::string error;
    if (!readJson(practiceFile, v, error)) return Generated{{}, {error}};
    ValueView view = v;
    Generator g(view, answers, lang);
    return g.run(practiceFile);
}

} // namespace kompou::practice
