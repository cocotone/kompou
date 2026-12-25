// The TypeScript text of a definition that `kompou import` writes: strings, keys, and objects and arrays printed
// inline when they fit in about 110 characters, else one member per line, with comments above members.
#pragma once

#include <string>
#include <string_view>
#include <utility>
#include <vector>

namespace kompou::ts {

/// `s` as a string literal in double quotes.
std::string q(std::string_view s);

/// `s` as the key of an object: bare when it is an identifier, else quoted.
std::string jsKey(std::string_view s);

/// `s` as the text of a `//` comment: what ends a line in JavaScript (LF, CR, U+2028, U+2029), and any other control
/// character, becomes a space. A string of a package in a comment must not go on as code.
std::string commentText(std::string_view s);

/// A JavaScript value to print: raw text, an object or an array.
struct Js {
    enum class Kind { Raw, Object, Array } kind = Kind::Raw;
    std::string raw;
    std::vector<std::pair<std::string, Js>> members;
    std::vector<std::string> comments;  // per member: comment lines printed above it
    std::vector<Js> items;
    bool multiline = false;

    static Js text(std::string_view s) { Js j; j.raw = q(s); return j; }
    static Js number(long long v) { Js j; j.raw = std::to_string(v); return j; }
    static Js boolean(bool b) { Js j; j.raw = b ? "true" : "false"; return j; }
    static Js null() { Js j; j.raw = "null"; return j; }
    static Js object(bool multi = false) { Js j; j.kind = Kind::Object; j.multiline = multi; return j; }
    static Js array(bool multi = false) { Js j; j.kind = Kind::Array; j.multiline = multi; return j; }

    Js& set(const std::string& k, Js v, const std::string& comment = {}) {
        members.emplace_back(k, std::move(v));
        comments.push_back(comment);
        return members.back().second;
    }
    Js& push(Js v) {
        items.push_back(std::move(v));
        return items.back();
    }
    bool has(const std::string& k) const {
        for (auto& [n, v] : members)
            if (n == k) return true;
        return false;
    }
    bool empty() const { return kind == Kind::Object ? members.empty() : kind == Kind::Array ? items.empty() : raw.empty(); }
};

/// `v` on one line.
std::string inlineJs(const Js& v);

/// `v` as it goes into the file. `column`: where the value starts on its line (to keep lines within about 110 characters).
std::string renderJs(const Js& v, int indent, size_t column);

} // namespace kompou::ts
