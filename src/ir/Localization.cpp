#include "ir/Localization.h"

#include "core/Json.h"
#include "core/Text.h"
#include "msi/UiStrings.h"

#include <choc/text/choc_JSON.h>

#include <windows.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <set>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::ir {

namespace {

constexpr const char* kToken = "!(loc.";

size_t distance(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t cost = std::tolower(a[i - 1]) == std::tolower(b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

std::string closest(const std::string& id, const std::map<std::string, std::string>& known) {
    std::string best;
    size_t bestD = 99;
    for (auto& [k, v] : known)
        if (auto d = distance(id, k); d < bestD) bestD = d, best = k;
    return bestD <= 3 ? best : std::string();
}

bool validId(const std::string& id) {
    if (id.empty()) return false;
    for (char c : id)
        if (!(std::isalnum(static_cast<unsigned char>(c)) || c == '_' || c == '.' || c == '-')) return false;
    return true;
}

std::string languageOf(const std::string& culture) {
    auto dash = culture.find('-');
    return toLowerAscii(dash == std::string::npos ? culture : culture.substr(0, dash));
}

std::string readAll(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    std::string s = ss.str();
    if (startsWith(s, "\xEF\xBB\xBF")) s = s.substr(3);
    return s;
}

/// JSON text of a string, keeping non-ASCII characters as UTF-8 (readable for translators).
std::string jsonText(const std::string& s) {
    std::string out = "\"";
    for (unsigned char c : s) {
        if (c == '"') out += "\\\"";
        else if (c == '\\') out += "\\\\";
        else if (c == '\n') out += "\\n";
        else if (c == '\r') out += "\\r";
        else if (c == '\t') out += "\\t";
        else if (c < 0x20) {
            char buf[8];
            snprintf(buf, sizeof buf, "\\u%04x", c);
            out += buf;
        } else out += char(c);
    }
    return out + "\"";
}

}  // namespace

bool cultureFromName(const std::string& name, Culture& out) {
    if (name.empty()) return false;
    auto w = widen(name);
    LCID lcid = LocaleNameToLCID(w.c_str(), 0);
    if (lcid == 0 || lcid == LOCALE_CUSTOM_UNSPECIFIED || lcid == LOCALE_CUSTOM_DEFAULT) return false;
    wchar_t neutral[4] = {};
    if (GetLocaleInfoEx(w.c_str(), LOCALE_INEUTRAL, neutral, 4) && neutral[0] == L'1')
        return false;  // "ja": a language without a region is not a ProductLanguage
    return cultureFromLcid(int(lcid), out);
}

bool cultureFromLcid(int lcid, Culture& out) {
    wchar_t buf[LOCALE_NAME_MAX_LENGTH] = {};
    if (lcid <= 0 || LCIDToLocaleName(LCID(lcid), buf, LOCALE_NAME_MAX_LENGTH, 0) == 0) return false;
    if (SUBLANGID(LANGIDFROMLCID(LCID(lcid))) == SUBLANG_NEUTRAL)
        return false;  // "ja" (0x0011): a language without a region is not a ProductLanguage
    DWORD cp = 0;
    GetLocaleInfoEx(buf, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER, reinterpret_cast<LPWSTR>(&cp),
                    sizeof(cp) / sizeof(wchar_t));
    out.name = narrow(buf);
    out.lcid = lcid;
    out.codepage = cp == CP_ACP ? 0 : int(cp);  // 0: Unicode-only locale
    return true;
}

std::string builtinTextLanguage(const std::string& culture) {
    auto lang = languageOf(culture);
    return lang == "en" || lang == "ja" ? lang : std::string();
}

bool resolveCulture(const std::string& requested, const std::string& definitionJson, Culture& out, Diagnostics& d) {
    if (!requested.empty()) {
        if (!cultureFromName(requested, out)) {
            d.error("KOMPOU0303", "--culture", "unknown culture '" + requested + "'",
                    "Use a Windows locale name with a region, e.g. en-US, ja-JP, de-DE, fr-FR, zh-CN.");
            return false;
        }
        out.requested = true;
        return true;
    }
    int lcid = 1033;
    try {
        auto root = json::parse(definitionJson);
        json::View v = root;
        if (v.isObject() && v.hasObjectMember("product")) {
            auto p = v["product"];
            if (p.isObject() && p.hasObjectMember("language")) {
                auto l = p["language"];
                if (l.isInt()) lcid = int(l.getInt64());
                else if (l.isFloat()) lcid = int(l.getFloat64());
            }
        }
    } catch (...) {
    }
    if (!cultureFromLcid(lcid, out)) cultureFromLcid(1033, out);
    return true;
}

bool packageCultures(const std::string& definitionJson, std::vector<Culture>& out, Diagnostics& d) {
    std::vector<std::string> names;
    try {
        auto root = json::parse(definitionJson);
        json::View v = root;
        for (auto key : {"macos", "pkg", "cultures"}) {
            if (!v.isObject() || !v.hasObjectMember(key)) return true;
            v = v[key];
        }
        if (!v.isArray()) return true;  // reported by the definition reader, as are items that are not strings
        for (uint32_t i = 0; i < v.size(); ++i) names.push_back(v[i].isString() ? std::string(v[i].getString()) : std::string());
    } catch (...) {
        return true;
    }
    bool ok = true;
    for (size_t i = 0; i < names.size(); ++i) {
        if (names[i].empty()) continue;
        const auto where = "macos.pkg.cultures[" + std::to_string(i) + "]";
        Culture c;
        if (!cultureFromName(names[i], c)) {
            d.error("KOMPOU0303", where, "unknown culture '" + names[i] + "'",
                    "Use a Windows locale name with a region, e.g. en-US, ja-JP, de-DE, fr-FR, zh-CN.");
            ok = false;
        } else if (std::any_of(out.begin(), out.end(), [&](auto& o) { return o.name == c.name; })) {
            d.error("KOMPOU1717", where, "'" + c.name + "' is listed twice", "List each language of the installer once.");
            ok = false;
        } else {
            out.push_back(c);
        }
    }
    return ok;
}

bool loadStringFile(const std::string& dir, const Culture& c, StringFile& out, Diagnostics& d) {
    std::error_code ec;
    fs::path base = fs::u8path(dir);
    fs::path file;
    for (auto name : {c.name, languageOf(c.name)}) {
        auto p = base / fs::u8path(name + ".json");
        if (fs::is_regular_file(p, ec)) {
            file = p;
            break;
        }
    }
    if (file.empty()) return true;
    out.path = file.u8string();
    const std::string where = out.path;

    choc::value::Value v;
    try {
        v = choc::json::parse(readAll(file));
    } catch (const choc::json::ParseError& e) {
        d.error("KOMPOU0302", where + ":" + std::to_string(e.lineAndColumn.line) + ":" + std::to_string(e.lineAndColumn.column),
                std::string("the strings file is not valid JSON: ") + e.what(), "Fix the JSON syntax (no comments, no trailing commas).");
        return false;
    } catch (const std::exception& e) {
        d.error("KOMPOU0302", where, std::string("the strings file is not valid JSON: ") + e.what(), "Fix the JSON syntax.");
        return false;
    }
    if (!v.isObject()) {
        d.error("KOMPOU0302", where, "a strings file is a JSON object", R"(e.g. { "culture": "de-DE", "strings": { ... }, "ui": { ... } })");
        return false;
    }
    bool ok = true;
    auto readMap = [&](const choc::value::ValueView& m, const std::string& key, std::map<std::string, std::string>& into) {
        if (!m.isObject()) {
            d.error("KOMPOU0302", where + ": " + key, "'" + key + "' must be an object of id -> text", R"(e.g. "strings": { "ProductName": "..." })");
            ok = false;
            return;
        }
        for (uint32_t i = 0; i < m.size(); ++i) {
            auto member = m.getObjectMemberAt(i);
            if (!member.value.isString()) {
                d.error("KOMPOU0302", where + ": " + key + "." + member.name, "expected a string", "Every text is a JSON string.");
                ok = false;
                continue;
            }
            into[member.name] = std::string(member.value.getString());
        }
    };
    for (uint32_t i = 0; i < v.size(); ++i) {
        auto member = v.getObjectMemberAt(i);
        std::string key = member.name;
        if (key == "culture") {
            std::string named = member.value.isString() ? std::string(member.value.getString()) : std::string();
            Culture fileCulture;
            if (!cultureFromName(named, fileCulture) && !iequals(named, languageOf(c.name))) {
                d.error("KOMPOU0306", where + ": culture", "'" + named + "' is not a culture", "e.g. \"culture\": \"" + c.name + "\".");
                ok = false;
            } else if (!iequals(named, c.name) && !iequals(named, languageOf(c.name))) {
                d.error("KOMPOU0306", where + ": culture", "the file is for '" + named + "', the build is for '" + c.name + "'",
                        "Name the file after its culture (strings/" + named + ".json).");
                ok = false;
            }
        } else if (key == "strings") readMap(member.value, key, out.strings);
        else if (key == "ui") readMap(member.value, key, out.ui);
        else if (key == "uiText") readMap(member.value, key, out.uiText);
        else if (key == "font") {
            auto f = member.value;
            if (f.isObject() && f.hasObjectMember("face") && f["face"].isString()) {
                out.fontFace = std::string(f["face"].getString());
                if (f.hasObjectMember("size") && (f["size"].isInt() || f["size"].isFloat()))
                    out.fontSize = f["size"].isInt() ? int(f["size"].getInt64()) : int(f["size"].getFloat64());
            } else {
                d.error("KOMPOU0302", where + ": font", "'font' must be { \"face\": \"...\", \"size\": 9 }", "Give the dialog font's face name.");
                ok = false;
            }
        } else if (key != "$schema" && key != "comment") {
            d.error("KOMPOU0306", where + ": " + key, "unknown key '" + key + "'", "Allowed keys: culture, font, strings, ui, uiText, comment.");
            ok = false;
        }
    }
    return ok;
}

bool substituteLoc(std::string& definitionJson, const Culture& c, const StringFile& sf, const std::string& stringsDir,
                   std::vector<LocUse>& uses, Diagnostics& d) {
    if (definitionJson.find(kToken) == std::string::npos) return true;
    json::Value root;
    try {
        root = json::parse(definitionJson);
    } catch (...) {
        return true;  // reported by the definition reader
    }
    bool ok = true, reportedNoFile = false;
    auto replace = [&](const std::string& s, const std::string& path) {
        std::string out;
        size_t pos = 0;
        for (;;) {
            auto start = s.find(kToken, pos);
            if (start == std::string::npos) break;
            auto end = s.find(')', start);
            if (end == std::string::npos) break;
            std::string id = s.substr(start + 6, end - start - 6);
            out += s.substr(pos, start - pos);
            pos = end + 1;
            if (!validId(id)) {
                out += s.substr(start, end + 1 - start);
                continue;
            }
            if (sf.path.empty()) {
                if (!reportedNoFile)
                    d.error("KOMPOU0300", path, "loc(\"" + id + "\") needs a strings file for " + c.name,
                            "Create " + (fs::u8path(stringsDir) / fs::u8path(c.name + ".json")).u8string() +
                                " with \"strings\": { \"" + id + "\": \"...\" }\n(kompou strings " + c.name +
                                " -o <file> writes a template).");
                reportedNoFile = true;
                ok = false;
                continue;
            }
            auto it = sf.strings.find(id);
            if (it == sf.strings.end()) {
                auto best = closest(id, sf.strings);
                d.error("KOMPOU0301", path, "'" + id + "' is not in " + sf.path,
                        best.empty() ? "Add \"" + id + "\": \"...\" to its \"strings\"." : "Did you mean '" + best + "'?");
                ok = false;
                continue;
            }
            out += it->second;
            uses.push_back({id, path, it->second});
        }
        return out + s.substr(pos);
    };
    std::function<void(json::Value&, const std::string&)> walk = [&](json::Value& v, const std::string& path) {
        if (auto s = std::get_if<std::string>(&v.data)) {
            if (s->find(kToken) != std::string::npos) *s = replace(*s, path);
        } else if (auto object = std::get_if<json::Object>(&v.data)) {
            for (auto& m : *object) walk(m.value, path + "." + m.name);
        } else if (auto array = std::get_if<json::Array>(&v.data)) {
            for (size_t i = 0; i < array->size(); ++i) walk((*array)[i], path + "[" + std::to_string(i) + "]");
        }
    };
    walk(root, "definition");
    definitionJson = json::toString(root);
    return ok;
}

void applyCulture(Package& pkg, const Culture& c, const StringFile& sf, const std::vector<LocUse>& uses, Diagnostics& d,
                  bool database) {
    auto& p = pkg.product;
    p.culture = c.name;
    if (!p.languageSet) p.language = c.lcid;
    else if (c.requested && p.language != c.lcid)
        d.warning("KOMPOU0307", "product.language",
                  "product.language " + std::to_string(p.language) + " is not the LCID of " + c.name + " (" + std::to_string(c.lcid) + ")",
                  "Leave product.language out: it follows the culture.");
    if (!p.codepageSet) {
        if (c.codepage == 0 && database)
            d.error("KOMPOU0304", "product.codepage", c.name + " has no ANSI code page, which the package database needs",
                    "Set product.codepage, e.g. 1252 when the texts are English only.");
        else if (c.codepage != 0) p.codepage = c.codepage;
    } else if (database && c.requested && c.codepage != 0 && p.codepage != c.codepage)
        d.warning("KOMPOU0307", "product.codepage",
                  "product.codepage " + std::to_string(p.codepage) + " is not the code page of " + c.name + " (" + std::to_string(c.codepage) + ")",
                  "Leave product.codepage out: it follows the culture.");

    // The texts of this culture must fit the database code page (checked per culture, with the
    // strings file and id, before the writer would report the table cell).
    std::set<std::string> reported;
    for (auto& u : uses)
        if (database && !representable(u.text, p.codepage) && reported.insert(u.id).second)
            d.error("KOMPOU0305", u.where, "'" + u.id + "' of " + sf.path + " cannot be written in code page " + std::to_string(p.codepage),
                    "Use the code page of the culture (leave product.codepage out) or change the text.");

    auto& u = pkg.ui;
    u.builtinTexts = builtinTextLanguage(c.name);
    u.cultureUi = sf.ui;
    u.cultureUiText = sf.uiText;
    u.cultureFontFace = sf.fontFace;
    u.cultureFontSize = sf.fontSize;
    std::error_code ec;
    auto rel = sf.path.empty() ? fs::path() : fs::relative(fs::u8path(sf.path), fs::u8path(pkg.baseDir), ec);
    u.stringsFile = sf.path.empty() ? std::string() : (ec || rel.empty() ? sf.path : rel.generic_u8string());
}

std::string stringFileTemplate(const std::string& cultureName, const std::string& existing, int& added, Diagnostics& d) {
    added = 0;
    Culture c;
    if (!cultureFromName(cultureName, c)) {
        d.error("KOMPOU0303", "kompou strings", "unknown culture '" + cultureName + "'", "e.g. de-DE, fr-FR, zh-CN.");
        return {};
    }
    std::map<std::string, std::string> strings, ui, uiText;
    std::string face;
    int size = 0;
    std::vector<std::string> extraKeys;
    if (!existing.empty()) {
        try {
            auto v = choc::json::parse(existing);
            auto read = [](const choc::value::ValueView& m, std::map<std::string, std::string>& into) {
                if (!m.isObject()) return;
                for (uint32_t i = 0; i < m.size(); ++i) {
                    auto x = m.getObjectMemberAt(i);
                    if (x.value.isString()) into[x.name] = std::string(x.value.getString());
                }
            };
            if (v.hasObjectMember("strings")) read(v["strings"], strings);
            if (v.hasObjectMember("ui")) read(v["ui"], ui);
            // Ids renamed in v0.4.1: keep their translations under the new id.
            for (auto [from, to] : {std::pair{"WelcomeEulaTitle", "WelcomeLicenseTitle"}, {"InstallDirTitle", "FolderTitle"},
                                    {"InstallDirDescription", "FolderDescription"}, {"InstallDirLabel", "FolderLabel"}})
                if (ui.count(from) && !ui.count(to)) ui[to] = ui[from];
            if (v.hasObjectMember("uiText")) read(v["uiText"], uiText);
            if (v.hasObjectMember("font") && v["font"].isObject() && v["font"].hasObjectMember("face")) {
                face = std::string(v["font"]["face"].getString());
                if (v["font"].hasObjectMember("size") && v["font"]["size"].isInt()) size = int(v["font"]["size"].getInt64());
            }
        } catch (const std::exception& e) {
            d.error("KOMPOU0302", "kompou strings", std::string("the existing file is not valid JSON: ") + e.what(),
                    "Fix it, or write the template to another file.");
            return {};
        }
    }
    bool ja = builtinTextLanguage(c.name) == "ja";
    if (face.empty() && ja) face = "MS UI Gothic", size = 9;

    std::string out = "{\n  \"culture\": " + jsonText(c.name) + ",\n";
    if (!face.empty()) {
        out += "  \"font\": { \"face\": " + jsonText(face);
        if (size > 0) out += ", \"size\": " + std::to_string(size);
        out += " },\n";
    }
    out += "  \"strings\": {";
    bool first = true;
    for (auto& [k, v] : strings) {
        out += std::string(first ? "\n" : ",\n") + "    " + jsonText(k) + ": " + jsonText(v);
        first = false;
    }
    out += first ? "},\n" : "\n  },\n";
    auto section = [&](const char* name, const msi::UiText* table, size_t count, std::map<std::string, std::string>& have, bool last) {
        out += std::string("  \"") + name + "\": {\n";
        std::set<std::string> listed;
        for (size_t i = 0; i < count; ++i) {
            std::string id = table[i].id;
            if (!listed.insert(id).second) continue;
            std::string text;
            if (auto it = have.find(id); it != have.end()) text = it->second;
            else {
                text = ja ? table[i].ja : table[i].en;
                ++added;
            }
            out += std::string(i ? ",\n" : "") + "    " + jsonText(id) + ": " + jsonText(text);
        }
        out += std::string("\n  }") + (last ? "\n" : ",\n");
    };
    section("ui", msi::kUiStrings, msi::kUiStringCount, ui, false);
    section("uiText", msi::kUiTextRows, msi::kUiTextRowCount, uiText, true);
    return out + "}\n";
}

std::string stringFileOf(const std::string& culture, const std::vector<std::pair<std::string, std::string>>& strings) {
    std::string out = "{\n  \"culture\": " + jsonText(culture) + ",\n  \"strings\": {";
    for (size_t i = 0; i < strings.size(); ++i)
        out += (i ? ",\n    " : "\n    ") + jsonText(strings[i].first) + ": " + jsonText(strings[i].second);
    return out + "\n  }\n}\n";
}

}  // namespace kompou::ir
