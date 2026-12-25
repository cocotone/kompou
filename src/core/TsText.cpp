#include "core/TsText.h"

#include "core/Text.h"

#include <cstdio>

namespace kompou::ts {

std::string q(std::string_view s) {
    std::string o = "\"";
    for (unsigned char c : s) {
        switch (c) {
        case '\\': o += "\\\\"; break;
        case '"': o += "\\\""; break;
        case '\n': o += "\\n"; break;
        case '\r': o += "\\r"; break;
        case '\t': o += "\\t"; break;
        default:
            if (c < 0x20) {
                char b[8];
                snprintf(b, sizeof b, "\\x%02x", c);
                o += b;
            } else {
                o += char(c);
            }
        }
    }
    return o + "\"";
}

std::string jsKey(std::string_view s) {
    bool ok = !s.empty() && !(s[0] >= '0' && s[0] <= '9');
    for (char c : s)
        ok = ok && ((c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '$');
    return ok ? std::string(s) : q(s);
}

std::string commentText(std::string_view s) {
    std::string o;
    for (size_t i = 0; i < s.size(); ++i) {
        auto c = static_cast<unsigned char>(s[i]);
        if (c < 0x20 || c == 0x7F) {
            o += ' ';
        } else if (auto three = s.substr(i, 3); three == "\xE2\x80\xA8" || three == "\xE2\x80\xA9") {  // U+2028, U+2029
            o += ' ';
            i += 2;
        } else {
            o += s[i];
        }
    }
    return o;
}

std::string inlineJs(const Js& v) {
    switch (v.kind) {
    case Js::Kind::Raw: return v.raw;
    case Js::Kind::Object: {
        if (v.members.empty()) return "{}";
        std::string s = "{ ";
        for (size_t i = 0; i < v.members.size(); ++i)
            s += (i ? ", " : "") + jsKey(v.members[i].first) + ": " + inlineJs(v.members[i].second);
        return s + " }";
    }
    case Js::Kind::Array: {
        std::string s = "[";
        for (size_t i = 0; i < v.items.size(); ++i) s += (i ? ", " : "") + inlineJs(v.items[i]);
        return s + "]";
    }
    }
    return {};
}

namespace {

bool anyComment(const Js& v) {
    for (auto& c : v.comments)
        if (!c.empty()) return true;
    return false;
}

} // namespace

std::string renderJs(const Js& v, int indent, size_t column) {
    if (v.kind == Js::Kind::Raw) return v.raw;
    if (!v.multiline && !anyComment(v)) {
        auto s = inlineJs(v);
        if (column + s.size() <= 110) return s;
    }
    if (v.empty()) return v.kind == Js::Kind::Object ? "{}" : "[]";
    std::string pad(size_t(indent), ' '), pad2(size_t(indent + 2), ' ');
    std::string s = v.kind == Js::Kind::Object ? "{\n" : "[\n";
    if (v.kind == Js::Kind::Object) {
        for (size_t i = 0; i < v.members.size(); ++i) {
            if (!v.comments[i].empty())
                for (auto& line : split(v.comments[i], '\n')) s += pad2 + "// " + commentText(line) + "\n";
            auto k = jsKey(v.members[i].first);
            s += pad2 + k + ": " + renderJs(v.members[i].second, indent + 2, size_t(indent) + 4 + k.size()) + ",\n";
        }
        return s + pad + "}";
    }
    for (auto& item : v.items) s += pad2 + renderJs(item, indent + 2, size_t(indent) + 2) + ",\n";
    return s + pad + "]";
}

} // namespace kompou::ts
