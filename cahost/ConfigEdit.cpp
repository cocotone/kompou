// Kompou custom action host (0BSD, see cahost/LICENSE): XML and JSON configuration file edits.
#include "ConfigEdit.h"

#include <windows.h>
#include <aclapi.h>
#include <msxml6.h>
#include <sddl.h>

#include <cstdio>
#include <vector>

namespace kompou::cahost {

namespace {

// =================================================================== JSON
// A small JSON document model that keeps the order of the members and the text of the numbers,
// so that an edit changes as little of the file as possible.
struct Json {
    enum Kind { Null, Bool, Number, String, Array, Object } kind = Null;
    std::string text;                                    // Bool: true/false, Number: as written, String: the value
    std::vector<Json> items;                             // Array
    std::vector<std::pair<std::string, Json>> members;   // Object
    bool oneLine = false;                                // Array, Object: written on one line in the file

    Json* member(const std::string& name) {
        for (auto& [k, v] : members)
            if (k == name) return &v;
        return nullptr;
    }
};

class JsonParser {
public:
    explicit JsonParser(const std::string& s) : s_(s) {}

    bool parse(Json& out, std::string& error) {
        try {
            out = value();
            ws();
            if (i_ != s_.size()) fail("unexpected text after the value");
            return true;
        } catch (const std::string& e) {
            error = e;
            return false;
        }
    }

private:
    const std::string& s_;
    size_t i_ = 0;
    int depth_ = 0;  // nesting of the value being read
    static constexpr int kMaxDepth = 256;

    [[noreturn]] void fail(const std::string& what) {
        size_t line = 1;
        for (size_t k = 0; k < i_ && k < s_.size(); ++k)
            if (s_[k] == '\n') ++line;
        throw "invalid JSON (line " + std::to_string(line) + "): " + what;
    }
    void ws() {
        while (i_ < s_.size() && (s_[i_] == ' ' || s_[i_] == '\t' || s_[i_] == '\r' || s_[i_] == '\n')) ++i_;
    }
    bool lit(const char* w) {
        size_t n = strlen(w);
        if (s_.compare(i_, n, w) != 0) return false;
        i_ += n;
        return true;
    }
    static void utf8(std::string& o, unsigned cp) {
        if (cp < 0x80) o += char(cp);
        else if (cp < 0x800) o += char(0xC0 | (cp >> 6)), o += char(0x80 | (cp & 0x3F));
        else if (cp < 0x10000) o += char(0xE0 | (cp >> 12)), o += char(0x80 | ((cp >> 6) & 0x3F)), o += char(0x80 | (cp & 0x3F));
        else
            o += char(0xF0 | (cp >> 18)), o += char(0x80 | ((cp >> 12) & 0x3F)), o += char(0x80 | ((cp >> 6) & 0x3F)),
                o += char(0x80 | (cp & 0x3F));
    }
    unsigned hex4() {
        if (i_ + 4 > s_.size()) fail("bad \\u escape");
        unsigned v = 0;
        for (int k = 0; k < 4; ++k) {
            char c = s_[i_++];
            v <<= 4;
            if (c >= '0' && c <= '9') v |= unsigned(c - '0');
            else if (c >= 'a' && c <= 'f') v |= unsigned(c - 'a' + 10);
            else if (c >= 'A' && c <= 'F') v |= unsigned(c - 'A' + 10);
            else fail("bad \\u escape");
        }
        return v;
    }
    std::string str() {
        ++i_;  // "
        std::string o;
        for (;;) {
            if (i_ >= s_.size()) fail("unterminated string");
            char c = s_[i_++];
            if (c == '"') return o;
            if (c != '\\') {
                o += c;
                continue;
            }
            if (i_ >= s_.size()) fail("unterminated string");
            char e = s_[i_++];
            switch (e) {
            case '"': o += '"'; break;
            case '\\': o += '\\'; break;
            case '/': o += '/'; break;
            case 'b': o += '\b'; break;
            case 'f': o += '\f'; break;
            case 'n': o += '\n'; break;
            case 'r': o += '\r'; break;
            case 't': o += '\t'; break;
            case 'u': {
                unsigned cp = hex4();
                if (cp >= 0xD800 && cp < 0xDC00 && s_.compare(i_, 2, "\\u") == 0) {
                    i_ += 2;
                    unsigned lo = hex4();
                    cp = 0x10000 + ((cp - 0xD800) << 10) + (lo - 0xDC00);
                }
                utf8(o, cp);
                break;
            }
            default: fail(std::string("bad escape \\") + e);
            }
        }
    }
    Json value() {
        ws();
        if (i_ >= s_.size()) fail("unexpected end");
        Json j;
        char c = s_[i_];
        size_t start = i_;
        // Objects and arrays are read recursively: limit the nesting so that a file cannot exhaust the stack.
        struct Nest {
            int& d;
            ~Nest() { --d; }
        } nest{++depth_};
        if (depth_ > kMaxDepth) fail("nested deeper than " + std::to_string(kMaxDepth) + " levels");
        auto done = [&] {
            j.oneLine = s_.find('\n', start) >= i_;
            return j;
        };
        if (c == '{') {
            j.kind = Json::Object;
            ++i_;
            ws();
            if (i_ < s_.size() && s_[i_] == '}') {
                ++i_;
                return done();
            }
            for (;;) {
                ws();
                if (i_ >= s_.size() || s_[i_] != '"') fail("expected a member name");
                std::string k = str();
                ws();
                if (i_ >= s_.size() || s_[i_] != ':') fail("expected ':'");
                ++i_;
                j.members.emplace_back(k, value());
                ws();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == '}') { ++i_; return done(); }
                fail("expected ',' or '}'");
            }
        }
        if (c == '[') {
            j.kind = Json::Array;
            ++i_;
            ws();
            if (i_ < s_.size() && s_[i_] == ']') {
                ++i_;
                return done();
            }
            for (;;) {
                j.items.push_back(value());
                ws();
                if (i_ < s_.size() && s_[i_] == ',') { ++i_; continue; }
                if (i_ < s_.size() && s_[i_] == ']') { ++i_; return done(); }
                fail("expected ',' or ']'");
            }
        }
        if (c == '"') {
            j.kind = Json::String;
            j.text = str();
            return j;
        }
        if (lit("true")) { j.kind = Json::Bool; j.text = "true"; return j; }
        if (lit("false")) { j.kind = Json::Bool; j.text = "false"; return j; }
        if (lit("null")) return j;
        if (s_[i_] == '-') ++i_;
        while (i_ < s_.size() && (isdigit((unsigned char)s_[i_]) || s_[i_] == '.' || s_[i_] == 'e' || s_[i_] == 'E' ||
                                  s_[i_] == '+' || s_[i_] == '-'))
            ++i_;
        if (i_ == start || (i_ == start + 1 && s_[start] == '-')) fail("unexpected character");
        j.kind = Json::Number;
        j.text = s_.substr(start, i_ - start);
        double d;
        if (sscanf_s(j.text.c_str(), "%lf", &d) != 1) fail("bad number " + j.text);
        return j;
    }
};

std::string quote(const std::string& s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '"': o += "\\\""; break;
        case '\\': o += "\\\\"; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        case '\b': o += "\\b"; break;
        case '\f': o += "\\f"; break;
        default:
            if (c < 0x20) {
                char b[8];
                snprintf(b, sizeof b, "\\u%04x", c);
                o += b;
            } else o += char(c);
        }
    }
    return o + "\"";
}

struct JsonStyle {
    std::string indent = "  ";  // empty = on one line
    std::string newline = "\n";
};

void write(std::string& o, const Json& j, const JsonStyle& st, int depth) {
    if (j.oneLine && !st.indent.empty() && (j.kind == Json::Array || j.kind == Json::Object)) {
        write(o, j, JsonStyle{"", st.newline}, depth);
        return;
    }
    auto pad = [&](int d) {
        o += st.newline;
        for (int k = 0; k < d; ++k) o += st.indent;
    };
    switch (j.kind) {
    case Json::Null: o += "null"; break;
    case Json::Bool:
    case Json::Number: o += j.text; break;
    case Json::String: o += quote(j.text); break;
    case Json::Array:
        if (j.items.empty()) { o += "[]"; break; }
        o += "[";
        for (size_t k = 0; k < j.items.size(); ++k) {
            if (k) o += ",";
            if (st.indent.empty()) { if (k) o += " "; }
            else pad(depth + 1);
            write(o, j.items[k], st, depth + 1);
        }
        if (!st.indent.empty()) pad(depth);
        o += "]";
        break;
    case Json::Object:
        if (j.members.empty()) { o += "{}"; break; }
        o += "{";
        for (size_t k = 0; k < j.members.size(); ++k) {
            if (k) o += ",";
            if (st.indent.empty()) { if (k) o += " "; }
            else pad(depth + 1);
            o += quote(j.members[k].first) + ": ";
            write(o, j.members[k].second, st, depth + 1);
        }
        if (!st.indent.empty()) pad(depth);
        o += "}";
        break;
    }
}

std::string toText(const Json& j, const JsonStyle& st = {"", "\n"}) {
    std::string o;
    write(o, j, st, 0);
    return o;
}

bool parseJson(const std::string& text, Json& out, std::string& error) { return JsonParser(text).parse(out, error); }

/// "/a/b~1c/0" -> {"a", "b/c", "0"}.
bool splitPointer(const std::string& p, std::vector<std::string>& out, std::string& error) {
    out.clear();
    if (p.empty()) return true;
    if (p[0] != '/') {
        error = "a JSON pointer starts with '/': " + p;
        return false;
    }
    std::string cur;
    for (size_t k = 1; k <= p.size(); ++k) {
        if (k == p.size() || p[k] == '/') {
            out.push_back(cur);
            cur.clear();
        } else if (p[k] == '~' && k + 1 < p.size() && (p[k + 1] == '0' || p[k + 1] == '1')) {
            cur += p[k + 1] == '0' ? '~' : '/';
            ++k;
        } else cur += p[k];
    }
    return true;
}

std::string escapeToken(const std::string& t) {
    std::string o;
    for (char c : t) {
        if (c == '~') o += "~0";
        else if (c == '/') o += "~1";
        else o += c;
    }
    return o;
}

bool arrayIndex(const std::string& t, size_t& out) {
    if (t.empty() || t.size() > 9) return false;
    for (char c : t)
        if (!isdigit((unsigned char)c)) return false;
    if (t.size() > 1 && t[0] == '0') return false;
    out = size_t(std::stoul(t));
    return true;
}

struct JsonFile {
    Json root;
    bool bom = false;
    JsonStyle style;
    bool finalNewline = true;
};

bool loadJson(const ConfigFile& file, JsonFile& jf, std::string& error) {
    std::string text;
    if (!file.read(text, error)) return false;
    if (text.compare(0, 3, "\xEF\xBB\xBF") == 0) {
        jf.bom = true;
        text.erase(0, 3);
    }
    jf.style.newline = text.find("\r\n") != std::string::npos ? "\r\n" : "\n";
    // The indentation of the first indented line.
    jf.style.indent = "  ";
    size_t nl = text.find('\n');
    while (nl != std::string::npos && nl + 1 < text.size()) {
        size_t k = nl + 1, e = k;
        while (e < text.size() && (text[e] == ' ' || text[e] == '\t')) ++e;
        if (e > k && e < text.size() && text[e] != '\r' && text[e] != '\n') {
            jf.style.indent = text.substr(k, e - k);
            break;
        }
        nl = text.find('\n', k);
    }
    size_t end = text.find_last_not_of(" \t");
    jf.finalNewline = end != std::string::npos && text[end] == '\n';
    std::string body = text;
    if (body.find_first_not_of(" \t\r\n") == std::string::npos) body = "{}";  // an empty file
    return parseJson(body, jf.root, error);
}

bool saveJson(ConfigFile& file, const JsonFile& jf, std::string& error) {
    std::string o = jf.bom ? "\xEF\xBB\xBF" : "";
    write(o, jf.root, jf.style, 0);
    if (jf.finalNewline) o += jf.style.newline;
    return file.write(o, error);
}

bool jsonValue(const ConfigEdit& e, Json& out, std::string& error) {
    out = {};
    if (e.type == "string") {
        out.kind = Json::String;
        out.text = e.value;
    } else if (e.type == "number") {
        if (!parseJson(e.value, out, error) || out.kind != Json::Number) {
            error = "the value is not a number";  // not the value itself: it may be a secret, and this goes to the log
            return false;
        }
    } else if (e.type == "boolean") {
        out.kind = Json::Bool;
        if (e.value == "true" || e.value == "1") out.text = "true";
        else if (e.value == "false" || e.value == "0" || e.value.empty()) out.text = "false";
        else {
            error = "the value is not true or false";
            return false;
        }
    } else if (!parseJson(e.value, out, error)) {
        error = "the value is not JSON: " + error;
        return false;
    }
    return true;
}

/// Finds the parent of the last token; with `create`, adds the missing objects on the way and
/// reports the path of the first one it added in `created`.
Json* jsonParent(Json& root, const std::vector<std::string>& tokens, bool create, std::string& created, std::string& error) {
    Json* cur = &root;
    std::string path;
    for (size_t k = 0; k + 1 < tokens.size(); ++k) {
        const std::string& t = tokens[k];
        path += "/" + escapeToken(t);
        if (cur->kind == Json::Object) {
            Json* next = cur->member(t);
            if (!next) {
                if (!create) return nullptr;
                if (created.empty()) created = path;
                Json obj;
                obj.kind = Json::Object;
                cur->members.emplace_back(t, obj);
                next = &cur->members.back().second;
            }
            cur = next;
        } else if (cur->kind == Json::Array) {
            size_t i;
            if (!arrayIndex(t, i) || i >= cur->items.size()) {
                if (!create) return nullptr;
                error = "array index '" + t + "' does not exist";
                return nullptr;
            }
            cur = &cur->items[i];
        } else {
            if (!create) return nullptr;
            error = "'" + path.substr(0, path.rfind('/')) + "' is not an object or array";
            return nullptr;
        }
    }
    return cur;
}

bool applyJson(ConfigFile& file, const ConfigEdit& e, ConfigOriginal* orig, std::string& error) {
    JsonFile jf;
    if (!loadJson(file, jf, error)) return false;
    std::vector<std::string> tokens;
    if (!splitPointer(e.path, tokens, error)) return false;
    if (tokens.empty()) {
        error = "the pointer must name a member, not the whole document";
        return false;
    }
    ConfigOriginal o;
    const std::string& last = tokens.back();
    if (e.action == "remove") {
        std::string ignored;
        Json* parent = jsonParent(jf.root, tokens, false, ignored, error);
        if (!parent) {
            if (orig) *orig = o;
            return error.empty();
        }
        o.parent = e.path.substr(0, e.path.rfind('/'));
        o.key = last;
        if (parent->kind == Json::Object) {
            for (auto it = parent->members.begin(); it != parent->members.end(); ++it)
                if (it->first == last) {
                    o.existed = true;
                    o.value = toText(it->second);
                    if (it != parent->members.begin()) o.after = std::prev(it)->first;
                    parent->members.erase(it);
                    break;
                }
        } else if (parent->kind == Json::Array) {
            size_t i;
            if (arrayIndex(last, i) && i < parent->items.size()) {
                o.existed = true;
                o.value = toText(parent->items[i]);
                parent->items.erase(parent->items.begin() + std::ptrdiff_t(i));
            }
        }
        if (orig) *orig = o;
        return !o.existed || saveJson(file, jf, error);
    }
    Json v;
    if (!jsonValue(e, v, error)) return false;
    Json* parent = jsonParent(jf.root, tokens, true, o.created, error);
    if (!parent) return false;
    if (parent->kind == Json::Object) {
        if (Json* m = parent->member(last)) {
            o.existed = true;
            o.value = toText(*m);
            *m = v;
        } else {
            if (o.created.empty()) o.created = e.path;
            parent->members.emplace_back(last, v);
        }
    } else if (parent->kind == Json::Array) {
        size_t i;
        if (last == "-" || (arrayIndex(last, i) && i == parent->items.size())) {
            if (o.created.empty()) o.created = e.path.substr(0, e.path.rfind('/')) + "/" + std::to_string(parent->items.size());
            parent->items.push_back(v);
        } else if (arrayIndex(last, i) && i < parent->items.size()) {
            o.existed = true;
            o.value = toText(parent->items[i]);
            parent->items[i] = v;
        } else {
            error = "array index '" + last + "' does not exist";
            return false;
        }
    } else {
        error = "the parent of '" + e.path + "' is not an object or array";
        return false;
    }
    if (orig) *orig = o;
    return saveJson(file, jf, error);
}

bool restoreJson(ConfigFile& file, const ConfigEdit& e, const ConfigOriginal& o, std::string& error) {
    JsonFile jf;
    if (file.missing()) return true;
    if (!loadJson(file, jf, error)) return false;
    std::vector<std::string> tokens;
    std::string ignored;
    if (e.action == "remove") {
        if (!o.existed) return true;
        Json v;
        if (!parseJson(o.value, v, error)) return false;
        std::string path = o.parent + "/" + escapeToken(o.key);
        if (!splitPointer(path, tokens, error)) return false;
        Json* parent = jsonParent(jf.root, tokens, false, ignored, error);
        if (!parent) return true;
        size_t i;
        if (parent->kind == Json::Object) {
            if (Json* m = parent->member(o.key)) *m = v;
            else {
                // Back in its place: after the member that was before it, if that is still there.
                auto at = parent->members.end();
                if (o.after.empty()) at = parent->members.begin();
                else
                    for (auto it = parent->members.begin(); it != parent->members.end(); ++it)
                        if (it->first == o.after) at = std::next(it);
                parent->members.insert(at, {o.key, v});
            }
        } else if (parent->kind == Json::Array && arrayIndex(o.key, i))
            parent->items.insert(parent->items.begin() + std::ptrdiff_t(std::min(i, parent->items.size())), v);
        return saveJson(file, jf, error);
    }
    if (o.existed) {
        Json v;
        if (!parseJson(o.value, v, error)) return false;
        if (!splitPointer(e.path, tokens, error)) return false;
        Json* parent = jsonParent(jf.root, tokens, false, ignored, error);
        if (!parent) return true;
        size_t i;
        if (parent->kind == Json::Object) {
            if (Json* m = parent->member(tokens.back())) *m = v;
            else parent->members.emplace_back(tokens.back(), v);
        } else if (parent->kind == Json::Array && arrayIndex(tokens.back(), i) && i < parent->items.size())
            parent->items[i] = v;
        return saveJson(file, jf, error);
    }
    if (o.created.empty()) return true;
    if (!splitPointer(o.created, tokens, error) || tokens.empty()) return false;
    Json* parent = jsonParent(jf.root, tokens, false, ignored, error);
    if (!parent) return true;
    size_t i;
    if (parent->kind == Json::Object) {
        for (auto it = parent->members.begin(); it != parent->members.end(); ++it)
            if (it->first == tokens.back()) {
                parent->members.erase(it);
                break;
            }
    } else if (parent->kind == Json::Array && arrayIndex(tokens.back(), i) && i < parent->items.size())
        parent->items.erase(parent->items.begin() + std::ptrdiff_t(i));
    return saveJson(file, jf, error);
}

// =================================================================== XML (MSXML 6)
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
    explicit operator bool() const { return p != nullptr; }
};

struct Bstr {
    BSTR b = nullptr;
    Bstr() = default;
    explicit Bstr(const std::wstring& s) : b(SysAllocStringLen(s.data(), UINT(s.size()))) {}
    Bstr(const Bstr&) = delete;
    Bstr& operator=(const Bstr&) = delete;
    ~Bstr() { SysFreeString(b); }
    std::wstring str() const { return b ? std::wstring(b, SysStringLen(b)) : std::wstring(); }
};

std::wstring w(const std::string& s) {
    if (s.empty()) return {};
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring r(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), r.data(), n);
    return r;
}
std::string u(const std::wstring& s) {
    if (s.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0, nullptr, nullptr);
    std::string r(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, s.data(), int(s.size()), r.data(), n, nullptr, nullptr);
    return r;
}

struct ComInit {
    bool uninit = false;
    ComInit() {
        HRESULT hr = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        uninit = SUCCEEDED(hr);
    }
    ~ComInit() { if (uninit) CoUninitialize(); }
};

/// MSXML writes the prolog its own way: gives `out` (what it saved) the byte order mark, the line
/// break after the XML declaration, the text after the root element and the "<a />" spelling of
/// empty elements that `orig` (the file as it was) had.
std::string keepXmlStyle(std::string orig, std::string out) {
    const std::string bom = "\xEF\xBB\xBF";
    bool origBom = orig.rfind(bom, 0) == 0;
    if (origBom) orig.erase(0, 3);
    if (out.rfind(bom, 0) == 0) out.erase(0, 3);
    auto ws = [](const std::string& s, size_t from) {
        size_t e = from;
        while (e < s.size() && (s[e] == ' ' || s[e] == '\t' || s[e] == '\r' || s[e] == '\n')) ++e;
        return e;
    };
    bool origDecl = orig.rfind("<?xml", 0) == 0, outDecl = out.rfind("<?xml", 0) == 0;
    size_t oe = origDecl ? orig.find("?>") : std::string::npos, ue = outDecl ? out.find("?>") : std::string::npos;
    if (origDecl && outDecl && oe != std::string::npos && ue != std::string::npos) {
        // Keep the original declaration and the white space after it.
        out = orig.substr(0, ws(orig, oe + 2)) + out.substr(ws(out, ue + 2));
    } else if (!origDecl && outDecl && ue != std::string::npos) {
        out.erase(0, ws(out, ue + 2));
    }
    // MSXML writes CRLF line breaks; keep LF ones.
    if (orig.find("\r\n") == std::string::npos) {
        std::string r;
        for (size_t i = 0; i < out.size(); ++i)
            if (!(out[i] == '\r' && i + 1 < out.size() && out[i + 1] == '\n')) r += out[i];
        out = r;
    }
    size_t ot = orig.find_last_of('>'), ut = out.find_last_of('>');
    if (ot != std::string::npos && ut != std::string::npos) out = out.substr(0, ut + 1) + orig.substr(ot + 1);
    // "<a />" instead of "<a/>" when the file wrote empty elements so.
    auto spaced = [](const std::string& s, size_t& tight) {
        size_t n = 0;
        tight = 0;
        for (size_t p = s.find("/>"); p != std::string::npos; p = s.find("/>", p + 2)) {
            if (p > 0 && s[p - 1] == ' ') ++n;
            else ++tight;
        }
        return n;
    };
    size_t tight = 0;
    if (spaced(orig, tight) > 0 && tight == 0) {
        std::string r;
        r.reserve(out.size() + 64);
        for (size_t i = 0; i < out.size(); ++i) {
            if (out[i] == '/' && i + 1 < out.size() && out[i + 1] == '>' && i > 0 && out[i - 1] != ' ') r += ' ';
            r += out[i];
        }
        out = r;
    }
    return (origBom ? bom : std::string()) + out;
}

/// A stream in memory that holds `text`, at its start.
bool memoryStream(const std::string& text, Com<IStream>& out) {
    if (FAILED(CreateStreamOnHGlobal(nullptr, TRUE, out.put()))) return false;
    ULONG written = 0;
    if (!text.empty() && (FAILED(out->Write(text.data(), ULONG(text.size()), &written)) || written != text.size())) return false;
    return SUCCEEDED(out->Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr));
}

bool streamText(IStream* stream, std::string& out) {
    STATSTG st{};
    if (FAILED(stream->Stat(&st, STATFLAG_NONAME)) || st.cbSize.HighPart) return false;
    out.resize(st.cbSize.LowPart);
    ULONG got = 0;
    if (FAILED(stream->Seek(LARGE_INTEGER{}, STREAM_SEEK_SET, nullptr))) return false;
    return out.empty() || (SUCCEEDED(stream->Read(out.data(), ULONG(out.size()), &got)) && got == out.size());
}

class XmlDoc {
public:
    Com<IXMLDOMDocument2> doc;
    std::string original;  // the file as it was loaded

    bool load(const ConfigFile& file, const ConfigEdit& e, std::string& error) {
        if (!file.read(original, error)) return false;
        if (FAILED(CoCreateInstance(__uuidof(DOMDocument60), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IXMLDOMDocument2),
                                    reinterpret_cast<void**>(doc.put())))) {
            error = "MSXML 6 is not available";
            return false;
        }
        doc->put_async(VARIANT_FALSE);
        doc->put_preserveWhiteSpace(VARIANT_TRUE);
        doc->put_resolveExternals(VARIANT_FALSE);
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(L"XPath");
        doc->setProperty(Bstr(L"SelectionLanguage").b, v);
        VariantClear(&v);
        std::wstring ns;
        for (auto& [prefix, uri] : e.namespaces) ns += (ns.empty() ? L"" : L" ") + (L"xmlns:" + w(prefix) + L"='" + w(uri) + L"'");
        if (!ns.empty()) {
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocStringLen(ns.data(), UINT(ns.size()));
            doc->setProperty(Bstr(L"SelectionNamespaces").b, v);
            VariantClear(&v);
        }
        // From memory, not by name: the open file is the one that was checked.
        Com<IStream> stream;
        if (!memoryStream(original, stream)) {
            error = "out of memory";
            return false;
        }
        v.vt = VT_UNKNOWN;
        v.punkVal = stream.p;
        stream.p->AddRef();  // VariantClear releases it
        VARIANT_BOOL ok = VARIANT_FALSE;
        doc->load(v, &ok);
        VariantClear(&v);
        if (ok != VARIANT_TRUE) {
            error = "the file is not well-formed XML";
            Com<IXMLDOMParseError> pe;
            if (SUCCEEDED(doc->get_parseError(pe.put())) && pe) {
                Bstr reason;
                long line = 0;
                pe->get_reason(&reason.b);
                pe->get_line(&line);
                if (!reason.str().empty())
                    error = "not well-formed XML (line " + std::to_string(line) + "): " + u(reason.str());
                while (!error.empty() && (error.back() == '\n' || error.back() == '\r')) error.pop_back();
            }
            return false;
        }
        return true;
    }

    bool save(ConfigFile& file, std::string& error) {
        Com<IStream> stream;
        std::string saved;
        HRESULT hr = memoryStream({}, stream) ? S_OK : E_OUTOFMEMORY;
        if (SUCCEEDED(hr)) {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_UNKNOWN;
            v.punkVal = stream.p;
            stream.p->AddRef();  // VariantClear releases it
            hr = doc->save(v);
            VariantClear(&v);
        }
        if (SUCCEEDED(hr) && !streamText(stream.p, saved)) hr = E_FAIL;
        if (FAILED(hr)) {
            error = "cannot write the document (HRESULT 0x" + [&] {
                char b[16];
                snprintf(b, sizeof b, "%08lX", static_cast<unsigned long>(hr));
                return std::string(b);
            }() + ")";
            return false;
        }
        return file.write(keepXmlStyle(original, saved), error);
    }

    /// The node at `xpath` (nullptr when there is none). A bad expression is an error.
    bool select(const std::string& xpath, Com<IXMLDOMNode>& out, std::string& error) {
        HRESULT hr = doc->selectSingleNode(Bstr(w(xpath)).b, out.put());
        if (FAILED(hr)) {
            error = "invalid XPath '" + xpath + "'";
            return false;
        }
        return true;
    }
};

std::string nodeText(IXMLDOMNode* n) {
    Bstr t;
    n->get_text(&t.b);
    return u(t.str());
}

DOMNodeType nodeType(IXMLDOMNode* n) {
    DOMNodeType t = NODE_INVALID;
    n->get_nodeType(&t);
    return t;
}

/// Splits "a/b[@c='/']/@d" into parent "a/b[@c='/']" and last step "@d".
bool splitLast(const std::string& path, std::string& parent, std::string& last) {
    int depth = 0;
    char q = 0;
    size_t cut = std::string::npos;
    for (size_t k = 0; k < path.size(); ++k) {
        char c = path[k];
        if (q) { if (c == q) q = 0; continue; }
        if (c == '\'' || c == '"') q = c;
        else if (c == '[') ++depth;
        else if (c == ']') --depth;
        else if (c == '/' && depth == 0) cut = k;
    }
    if (cut == std::string::npos || cut == 0 || path[cut - 1] == '/') return false;
    parent = path.substr(0, cut);
    last = path.substr(cut + 1);
    return !last.empty();
}

bool isName(const std::string& s) {
    if (s.empty() || !(isalpha((unsigned char)s[0]) || s[0] == '_' || (unsigned char)s[0] >= 0x80)) return false;
    for (char c : s)
        if (!(isalnum((unsigned char)c) || c == '_' || c == '-' || c == '.' || c == ':' || (unsigned char)c >= 0x80)) return false;
    return true;
}

/// "name" or "name[@a='x' and @b=\"y\"]" -> element name and attributes. False for anything else.
bool parseStep(const std::string& step, std::string& name, std::vector<std::pair<std::string, std::string>>& attrs) {
    attrs.clear();
    size_t br = step.find('[');
    name = step.substr(0, br);
    if (!isName(name)) return false;
    if (br == std::string::npos) return true;
    if (step.back() != ']') return false;
    std::string pred = step.substr(br + 1, step.size() - br - 2);
    size_t k = 0;
    auto skip = [&] { while (k < pred.size() && pred[k] == ' ') ++k; };
    for (;;) {
        skip();
        if (k >= pred.size() || pred[k] != '@') return false;
        size_t s = ++k;
        while (k < pred.size() && pred[k] != '=' && pred[k] != ' ') ++k;
        std::string an = pred.substr(s, k - s);
        if (!isName(an)) return false;
        skip();
        if (k >= pred.size() || pred[k] != '=') return false;
        ++k;
        skip();
        if (k >= pred.size() || (pred[k] != '\'' && pred[k] != '"')) return false;
        char q = pred[k++];
        size_t e = pred.find(q, k);
        if (e == std::string::npos) return false;
        attrs.emplace_back(an, pred.substr(k, e - k));
        k = e + 1;
        skip();
        if (k >= pred.size()) return true;
        if (pred.compare(k, 3, "and") != 0) return false;
        k += 3;
    }
}

std::string namespaceOf(const std::string& qname, const ConfigEdit& e, IXMLDOMNode* parent) {
    size_t c = qname.find(':');
    if (c != std::string::npos) {
        std::string prefix = qname.substr(0, c);
        for (auto& [p, uri] : e.namespaces)
            if (p == prefix) return uri;
        return {};
    }
    // An unprefixed element takes the default namespace of its parent, as it would in the text.
    Bstr uri;
    if (parent) parent->get_namespaceURI(&uri.b);
    return u(uri.str());
}

/// Inserts `child` as the last element of `parent`, indented like the elements before it.
void appendIndented(IXMLDOMDocument2* doc, IXMLDOMNode* parent, IXMLDOMNode* child) {
    Com<IXMLDOMNode> last, prevWs;
    parent->get_lastChild(last.put());
    std::wstring closing, inner;
    if (last && nodeType(last.p) == NODE_TEXT) {
        Bstr t;
        last->get_text(&t.b);
        closing = t.str();
        bool blank = closing.find_first_not_of(L" \t\r\n") == std::wstring::npos;
        if (!blank) closing.clear();
        // The whitespace before the last element is the indentation of the children.
        Com<IXMLDOMNode> prev;
        last->get_previousSibling(prev.put());
        if (prev) {
            Com<IXMLDOMNode> ws;
            prev->get_previousSibling(ws.put());
            if (ws && nodeType(ws.p) == NODE_TEXT) {
                Bstr t2;
                ws->get_text(&t2.b);
                inner = t2.str();
                if (inner.find_first_not_of(L" \t\r\n") != std::wstring::npos) inner.clear();
            }
        }
        if (!closing.empty() && inner.empty()) inner = closing + L"  ";
    }
    Com<IXMLDOMNode> added;
    if (!closing.empty()) {
        Com<IXMLDOMText> ws;
        doc->createTextNode(Bstr(inner).b, ws.put());
        VARIANT ref;
        VariantInit(&ref);
        ref.vt = VT_UNKNOWN;
        ref.punkVal = last.p;
        last.p->AddRef();
        Com<IXMLDOMNode> r1, r2;
        parent->insertBefore(ws.p, ref, r1.put());
        parent->insertBefore(child, ref, r2.put());
        VariantClear(&ref);
    } else {
        parent->appendChild(child, added.put());
    }
}

/// The node at `path`, created if missing (only for simple steps: name, name[@a='v' and ...],
/// @attribute). `created` receives the path of the outermost created node.
bool ensureNode(XmlDoc& x, const ConfigEdit& e, const std::string& path, Com<IXMLDOMNode>& out, std::string& created,
                std::string& error) {
    if (!x.select(path, out, error)) return false;
    if (out) return true;
    std::string parentPath, last;
    if (!splitLast(path, parentPath, last)) {
        error = "'" + path + "' does not exist and cannot be created (the root element is missing)";
        return false;
    }
    Com<IXMLDOMNode> parent;
    if (!ensureNode(x, e, parentPath, parent, created, error)) return false;
    if (nodeType(parent.p) != NODE_ELEMENT) {
        error = "'" + parentPath + "' is not an element";
        return false;
    }
    Com<IXMLDOMElement> pe;
    parent->QueryInterface(__uuidof(IXMLDOMElement), reinterpret_cast<void**>(pe.put()));
    if (last[0] == '@') {
        std::string an = last.substr(1);
        if (!isName(an)) {
            error = "cannot create '" + last + "' in '" + parentPath + "'";
            return false;
        }
        VARIANT v;
        VariantInit(&v);
        v.vt = VT_BSTR;
        v.bstrVal = SysAllocString(L"");
        pe->setAttribute(Bstr(w(an)).b, v);
        VariantClear(&v);
    } else {
        std::string name;
        std::vector<std::pair<std::string, std::string>> attrs;
        if (!parseStep(last, name, attrs)) {
            error = "'" + path + "' does not exist and cannot be created: use steps like name, name[@key='value'] or @attribute";
            return false;
        }
        Com<IXMLDOMNode> node;
        VARIANT type;
        VariantInit(&type);
        type.vt = VT_I4;
        type.lVal = NODE_ELEMENT;
        std::string uri = namespaceOf(name, e, parent.p);
        // "x:b" under a parent whose default namespace is that of x: write <b>, as the file would.
        size_t colon = name.find(':');
        if (colon != std::string::npos) {
            Bstr parentUri, parentPrefix;
            parent->get_namespaceURI(&parentUri.b);
            parent->get_prefix(&parentPrefix.b);
            if (u(parentUri.str()) == uri && parentPrefix.str().empty()) name = name.substr(colon + 1);
        }
        x.doc->createNode(type, Bstr(w(name)).b, Bstr(w(uri)).b, node.put());
        Com<IXMLDOMElement> ne;
        node->QueryInterface(__uuidof(IXMLDOMElement), reinterpret_cast<void**>(ne.put()));
        for (auto& [an, av] : attrs) {
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_BSTR;
            v.bstrVal = SysAllocStringLen(w(av).data(), UINT(w(av).size()));
            ne->setAttribute(Bstr(w(an)).b, v);
            VariantClear(&v);
        }
        appendIndented(x.doc.p, parent.p, node.p);
    }
    if (created.empty()) created = path;
    if (!x.select(path, out, error)) return false;
    if (!out) {
        error = "'" + path + "' was created but the XPath does not find it (check the namespaces)";
        return false;
    }
    return true;
}

void removeNode(IXMLDOMNode* n) {
    if (nodeType(n) == NODE_ATTRIBUTE) {
        // The owner element of an attribute is found through the XPath "..".
        Com<IXMLDOMNode> owner;
        n->selectSingleNode(Bstr(L"..").b, owner.put());
        Com<IXMLDOMElement> el;
        if (owner && SUCCEEDED(owner->QueryInterface(__uuidof(IXMLDOMElement), reinterpret_cast<void**>(el.put())))) {
            Bstr name;
            n->get_nodeName(&name.b);
            el->removeAttribute(name.b);
        }
        return;
    }
    Com<IXMLDOMNode> parent, removed;
    n->get_parentNode(parent.put());
    if (!parent) return;
    // Also remove the indentation in front of the element.
    Com<IXMLDOMNode> prev;
    n->get_previousSibling(prev.put());
    if (prev && nodeType(prev.p) == NODE_TEXT) {
        Bstr t;
        prev->get_text(&t.b);
        if (t.str().find_first_not_of(L" \t\r\n") == std::wstring::npos) {
            Com<IXMLDOMNode> r;
            parent->removeChild(prev.p, r.put());
        }
    }
    parent->removeChild(n, removed.put());
}

bool applyXml(ConfigFile& file, const ConfigEdit& e, ConfigOriginal* orig, std::string& error) {
    ComInit com;
    XmlDoc x;
    if (!x.load(file, e, error)) return false;
    ConfigOriginal o;
    Com<IXMLDOMNode> node;
    if (e.action == "remove") {
        if (!x.select(e.path, node, error)) return false;
        if (node) {
            o.existed = true;
            if (nodeType(node.p) == NODE_ATTRIBUTE) {
                o.value = nodeText(node.p);
                std::string parentPath, last;
                if (splitLast(e.path, o.parent, last)) o.key = last;
            } else {
                Bstr xml;
                node->get_xml(&xml.b);
                o.value = u(xml.str());
                std::string last;
                splitLast(e.path, o.parent, last);
            }
            removeNode(node.p);
        }
        if (orig) *orig = o;
        return !o.existed || x.save(file, error);
    }
    if (!x.select(e.path, node, error)) return false;
    if (node) {
        o.existed = true;
        o.value = nodeText(node.p);
    } else if (!ensureNode(x, e, e.path, node, o.created, error)) {
        return false;
    }
    auto t = nodeType(node.p);
    if (t != NODE_ELEMENT && t != NODE_ATTRIBUTE && t != NODE_TEXT && t != NODE_CDATA_SECTION) {
        error = "'" + e.path + "' is not an element, attribute or text";
        return false;
    }
    node->put_text(Bstr(w(e.value)).b);
    if (orig) *orig = o;
    return x.save(file, error);
}

bool restoreXml(ConfigFile& file, const ConfigEdit& e, const ConfigOriginal& o, std::string& error) {
    if (file.missing()) return true;
    ComInit com;
    XmlDoc x;
    if (!x.load(file, e, error)) return false;
    Com<IXMLDOMNode> node;
    if (e.action == "remove") {
        if (!o.existed) return true;
        Com<IXMLDOMNode> parent;
        if (!x.select(o.parent, parent, error)) return false;
        if (!parent) return true;
        if (!o.key.empty() && o.key[0] == '@') {
            Com<IXMLDOMElement> el;
            if (FAILED(parent->QueryInterface(__uuidof(IXMLDOMElement), reinterpret_cast<void**>(el.put())))) return true;
            VARIANT v;
            VariantInit(&v);
            v.vt = VT_BSTR;
            std::wstring val = w(o.value);
            v.bstrVal = SysAllocStringLen(val.data(), UINT(val.size()));
            el->setAttribute(Bstr(w(o.key.substr(1))).b, v);
            VariantClear(&v);
        } else {
            // Parse the removed element in a document of its own and move it over.
            Com<IXMLDOMDocument2> frag;
            if (FAILED(CoCreateInstance(__uuidof(DOMDocument60), nullptr, CLSCTX_INPROC_SERVER, __uuidof(IXMLDOMDocument2),
                                        reinterpret_cast<void**>(frag.put()))))
                return true;
            VARIANT_BOOL ok = VARIANT_FALSE;
            frag->put_preserveWhiteSpace(VARIANT_TRUE);
            frag->loadXML(Bstr(w(o.value)).b, &ok);
            Com<IXMLDOMElement> root;
            if (ok != VARIANT_TRUE || FAILED(frag->get_documentElement(root.put())) || !root) {
                error = "cannot restore the removed node (its XML was not kept intact)";
                return false;
            }
            Com<IXMLDOMNode> copy;
            root->cloneNode(VARIANT_TRUE, copy.put());
            appendIndented(x.doc.p, parent.p, copy.p);
        }
        return x.save(file, error);
    }
    if (o.existed) {
        if (!x.select(e.path, node, error)) return false;
        if (!node) return true;
        DOMNodeType type = NODE_INVALID;
        node->get_nodeType(&type);
        if (o.value.empty() && type == NODE_ELEMENT) {
            // An empty text node would turn "<a/>" into "<a></a>".
            Com<IXMLDOMNode> child, removed;
            while (SUCCEEDED(node->get_firstChild(child.put())) && child) node->removeChild(child.p, removed.put());
        } else {
            node->put_text(Bstr(w(o.value)).b);
        }
        return x.save(file, error);
    }
    if (o.created.empty()) return true;
    if (!x.select(o.created, node, error)) return false;
    if (!node) return true;
    removeNode(node.p);
    return x.save(file, error);
}

} // namespace

std::string ConfigOriginal::toJson() const {
    Json j;
    j.kind = Json::Object;
    auto str = [](const std::string& s) {
        Json v;
        v.kind = Json::String;
        v.text = s;
        return v;
    };
    Json b;
    b.kind = Json::Bool;
    b.text = existed ? "true" : "false";
    j.members.emplace_back("existed", b);
    j.members.emplace_back("value", str(value));
    j.members.emplace_back("parent", str(parent));
    j.members.emplace_back("key", str(key));
    if (!after.empty()) j.members.emplace_back("after", str(after));
    j.members.emplace_back("created", str(created));
    return toText(j);
}

bool ConfigOriginal::fromJson(const std::string& json, ConfigOriginal& out) {
    Json j;
    std::string error;
    if (!parseJson(json, j, error) || j.kind != Json::Object) return false;
    out = {};
    if (Json* m = j.member("existed")) out.existed = m->text == "true";
    if (Json* m = j.member("value")) out.value = m->text;
    if (Json* m = j.member("parent")) out.parent = m->text;
    if (Json* m = j.member("key")) out.key = m->text;
    if (Json* m = j.member("after")) out.after = m->text;
    if (Json* m = j.member("created")) out.created = m->text;
    return true;
}

bool applyConfigEdit(ConfigFile& file, const ConfigEdit& e, ConfigOriginal* original, std::string& error) {
    error.clear();
    if (e.format == "json") return applyJson(file, e, original, error);
    return applyXml(file, e, original, error);
}

bool restoreConfigEdit(ConfigFile& file, const ConfigEdit& e, const ConfigOriginal& original, std::string& error) {
    error.clear();
    if (e.format == "json") return restoreJson(file, e, original, error);
    return restoreXml(file, e, original, error);
}

bool applyConfigEdit(const std::wstring& file, const ConfigEdit& e, ConfigOriginal* original, std::string& error) {
    ConfigFile f;
    return f.open(file, false, error) && applyConfigEdit(f, e, original, error);
}

bool restoreConfigEdit(const std::wstring& file, const ConfigEdit& e, const ConfigOriginal& original, std::string& error) {
    ConfigFile f;
    return f.open(file, false, error) && restoreConfigEdit(f, e, original, error);
}

// =================================================================== files edited as LocalSystem
namespace {

constexpr size_t kMaxConfigFile = 256 * 1024 * 1024;

/// DOMAIN\name of a SID, or the SID as text.
std::string accountOf(PSID sid) {
    wchar_t name[256], dom[256];
    DWORD n = 256, d = 256;
    SID_NAME_USE use;
    if (LookupAccountSidW(nullptr, sid, name, &n, dom, &d, &use)) return d ? u(dom) + "\\" + u(name) : u(name);
    LPWSTR text = nullptr;
    std::string r = "an unknown account";
    if (ConvertSidToStringSidW(sid, &text)) {
        r = u(text);
        LocalFree(text);
    }
    return r;
}

/// LocalSystem, the Administrators group or TrustedInstaller: owners whose files and folders a
/// user without administrator rights cannot have made or replaced.
bool administrativeOwner(PSID owner) {
    if (IsWellKnownSid(owner, WinLocalSystemSid) || IsWellKnownSid(owner, WinBuiltinAdministratorsSid)) return true;
    PSID trustedInstaller = nullptr;
    bool same = false;
    if (ConvertStringSidToSidW(L"S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", &trustedInstaller)) {
        same = EqualSid(owner, trustedInstaller) != FALSE;
        LocalFree(trustedInstaller);
    }
    return same;
}

} // namespace

bool ownedByAdministrators(const std::wstring& sddl, std::string& who) {
    who = "an unknown account";
    PSECURITY_DESCRIPTOR sd = nullptr;
    if (!ConvertStringSecurityDescriptorToSecurityDescriptorW(sddl.c_str(), SDDL_REVISION_1, &sd, nullptr)) return false;
    PSID owner = nullptr;
    BOOL defaulted = FALSE;
    bool trusted = false;
    if (GetSecurityDescriptorOwner(sd, &owner, &defaulted) && owner) {
        trusted = administrativeOwner(owner);
        who = accountOf(owner);
    }
    LocalFree(sd);
    return trusted;
}

bool checkFileForSystem(const std::wstring& file, std::wstring& full, std::string& error) {
    error.clear();
    DWORD n = GetFullPathNameW(file.c_str(), 0, nullptr, nullptr);
    if (n == 0) {
        error = "is not a valid path";
        return false;
    }
    full.assign(n, L'\0');
    full.resize(GetFullPathNameW(file.c_str(), n, full.data(), nullptr));
    // A local drive: no network share (\\server\share), no device or \\?\ path, no stream (file:name).
    bool drive = full.size() > 3 && iswalpha(full[0]) && full[1] == L':' && full[2] == L'\\';
    if (!drive || full.find_first_of(L":*?\"<>|", 2) != std::wstring::npos) {
        error = "is not a file on a local drive";
        return false;
    }
    std::wstring root = full.substr(0, 3);
    if (GetDriveTypeW(root.c_str()) != DRIVE_FIXED) {
        error = "is not on a local fixed drive";
        return false;
    }
    // The folders from the drive down, then the file itself (when it exists).
    std::vector<std::wstring> chain = {root};
    for (size_t k = full.find(L'\\', 3); k != std::wstring::npos; k = full.find(L'\\', k + 1)) chain.push_back(full.substr(0, k));
    chain.push_back(full);
    std::vector<std::wstring> present;
    for (auto& p : chain) {
        DWORD attributes = GetFileAttributesW(p.c_str());
        if (attributes == INVALID_FILE_ATTRIBUTES) {
            if (&p != &chain.back()) {
                error = "is in a folder that does not exist (" + u(p) + ")";
                return false;
            }
            continue;  // a missing file: nothing to change through it
        }
        // Junctions and symbolic links could point a step of the path anywhere.
        if (attributes & FILE_ATTRIBUTE_REPARSE_POINT) {
            error = "has a link (junction or symbolic link) in its path: " + u(p);
            return false;
        }
        if (&p == &chain.back() && (attributes & FILE_ATTRIBUTE_DIRECTORY)) {
            error = "is a folder";
            return false;
        }
        present.push_back(p);
    }
    if (present.size() == chain.size()) {
        // A second name of the file (a hard link) could be anywhere else.
        HANDLE h = CreateFileW(full.c_str(), FILE_READ_ATTRIBUTES, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr,
                               OPEN_EXISTING, FILE_FLAG_OPEN_REPARSE_POINT, nullptr);
        BY_HANDLE_FILE_INFORMATION info{};
        bool ok = h != INVALID_HANDLE_VALUE && GetFileInformationByHandle(h, &info);
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        if (!ok) {
            error = "cannot be opened (error " + std::to_string(GetLastError()) + ")";
            return false;
        }
        if (info.nNumberOfLinks > 1) {
            error = "has other names (hard links)";
            return false;
        }
    }
    // Every step must belong to the administrators: a user who owns a folder on the path decides what
    // lies below it.
    for (auto& p : present) {
        PSID owner = nullptr;
        PSECURITY_DESCRIPTOR sd = nullptr;
        DWORD rc = GetNamedSecurityInfoW(p.c_str(), SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &sd);
        if (rc != ERROR_SUCCESS || !owner) {
            if (sd) LocalFree(sd);
            error = "cannot read the owner of " + u(p) + " (error " + std::to_string(rc) + ")";
            return false;
        }
        bool trusted = administrativeOwner(owner);
        std::string who = trusted ? std::string() : accountOf(owner);
        LocalFree(sd);
        if (!trusted) {
            error = u(p) + " is owned by " + who + ", not by SYSTEM, Administrators or TrustedInstaller";
            return false;
        }
    }
    return true;
}

bool checkOpenFile(void* handle, const std::wstring& full, std::string& error) {
    BY_HANDLE_FILE_INFORMATION info{};
    if (!GetFileInformationByHandle(handle, &info)) {
        error = "cannot be checked (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (info.dwFileAttributes & (FILE_ATTRIBUTE_REPARSE_POINT | FILE_ATTRIBUTE_DIRECTORY)) {
        error = "is a link or a folder";
        return false;
    }
    if (info.nNumberOfLinks > 1) {
        error = "has other names (hard links)";
        return false;
    }
    // Where the file really is. `full` may have short names (PROGRA~1), which the final path never has.
    auto name = [](auto get) {
        std::wstring s(32768, L'\0');
        DWORD n = get(s.data(), DWORD(s.size()));
        s.resize(n < s.size() ? n : 0);
        return s;
    };
    std::wstring actual = name([&](wchar_t* b, DWORD n) { return GetFinalPathNameByHandleW(handle, b, n, FILE_NAME_NORMALIZED | VOLUME_NAME_DOS); });
    if (actual.empty()) {
        error = "cannot be checked (error " + std::to_string(GetLastError()) + ")";
        return false;
    }
    if (actual.rfind(L"\\\\?\\", 0) == 0) actual.erase(0, 4);
    std::wstring expected = name([&](wchar_t* b, DWORD n) { return GetLongPathNameW(full.c_str(), b, n); });
    if (expected.empty()) expected = full;
    if (CompareStringOrdinal(actual.c_str(), int(actual.size()), expected.c_str(), int(expected.size()), TRUE) != CSTR_EQUAL) {
        error = "leads to another file (" + u(actual) + ")";
        return false;
    }
    PSID owner = nullptr;
    PSECURITY_DESCRIPTOR sd = nullptr;
    DWORD rc = GetSecurityInfo(handle, SE_FILE_OBJECT, OWNER_SECURITY_INFORMATION, &owner, nullptr, nullptr, nullptr, &sd);
    bool trusted = rc == ERROR_SUCCESS && owner && administrativeOwner(owner);
    if (!trusted)
        error = rc == ERROR_SUCCESS && owner ? "is owned by " + accountOf(owner) + ", not by SYSTEM, Administrators or TrustedInstaller"
                                             : "has an owner that cannot be read (error " + std::to_string(rc) + ")";
    if (sd) LocalFree(sd);
    return trusted;
}

ConfigFile::~ConfigFile() {
    if (handle_) CloseHandle(handle_);
}

bool ConfigFile::open(const std::wstring& file, bool asSystem, std::string& error) {
    error.clear();
    std::wstring path = file;
    if (asSystem && !checkFileForSystem(file, path, error)) return false;
    // Others may read the file while it is open, but not write, rename or delete it.
    auto openFor = [&](DWORD access) {
        HANDLE h = CreateFileW(path.c_str(), access, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                               asSystem ? FILE_FLAG_OPEN_REPARSE_POINT : FILE_ATTRIBUTE_NORMAL, nullptr);
        return h == INVALID_HANDLE_VALUE ? nullptr : h;
    };
    handle_ = openFor(GENERIC_READ | GENERIC_WRITE);
    // A virus scanner or an indexer has it for a moment.
    for (int i = 0; !handle_ && GetLastError() == ERROR_SHARING_VIOLATION && i < 10; ++i) {
        Sleep(200);
        handle_ = openFor(GENERIC_READ | GENERIC_WRITE);
    }
    writable_ = handle_ != nullptr;
    if (!handle_) {
        openError_ = GetLastError();
        // Reading is enough for an edit that changes nothing.
        if (openError_ == ERROR_ACCESS_DENIED) handle_ = openFor(GENERIC_READ);
        if (!handle_) return true;
    }
    if (asSystem && !checkOpenFile(handle_, path, error)) {
        CloseHandle(handle_);
        handle_ = nullptr;
        return false;
    }
    return true;
}

bool ConfigFile::missing() const {
    return !handle_ && (openError_ == ERROR_FILE_NOT_FOUND || openError_ == ERROR_PATH_NOT_FOUND);
}

bool ConfigFile::read(std::string& out, std::string& error) const {
    if (!handle_) {
        error = missing() ? "the file does not exist" : "cannot open the file (error " + std::to_string(openError_) + ")";
        return false;
    }
    out.clear();
    LARGE_INTEGER size{};
    bool ok = GetFileSizeEx(handle_, &size) != FALSE;
    if (ok && size.QuadPart > LONGLONG(kMaxConfigFile)) {
        error = "the file is larger than 256 MB";
        return false;
    }
    ok = ok && SetFilePointerEx(handle_, LARGE_INTEGER{}, nullptr, FILE_BEGIN);
    if (ok) {
        out.resize(size_t(size.QuadPart));
        DWORD got = 0;
        ok = out.empty() || (ReadFile(handle_, out.data(), DWORD(out.size()), &got, nullptr) && got == out.size());
    }
    if (!ok) error = "cannot read the file (error " + std::to_string(GetLastError()) + ")";
    return ok;
}

bool ConfigFile::write(const std::string& text, std::string& error) {
    if (!handle_ || !writable_) {
        error = missing() ? "the file does not exist" : "cannot write the file (error " + std::to_string(openError_) + ")";
        return false;
    }
    DWORD written = 0;
    bool ok = SetFilePointerEx(handle_, LARGE_INTEGER{}, nullptr, FILE_BEGIN) &&
              (text.empty() || (WriteFile(handle_, text.data(), DWORD(text.size()), &written, nullptr) && written == text.size())) &&
              SetEndOfFile(handle_);
    if (!ok) error = "cannot write the file (error " + std::to_string(GetLastError()) + ")";
    return ok;
}

} // namespace kompou::cahost
