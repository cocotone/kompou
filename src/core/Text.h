// Small string helpers shared by every layer. All internal strings are UTF-8;
// conversion to UTF-16 happens only at Win32 API boundaries.
#pragma once

#include <algorithm>
#include <cstdint>
#include <string>
#include <string_view>
#include <vector>

namespace kompou {

std::wstring widen(std::string_view utf8);
std::string narrow(std::wstring_view utf16);
/// True when the text can be written in the code page without replacement characters
/// (0 = the neutral code page: ASCII only; 65001 = UTF-8).
bool representable(std::string_view utf8, int codepage);

inline std::string toUpperAscii(std::string s) {
    for (auto& c : s) if (c >= 'a' && c <= 'z') c = char(c - 'a' + 'A');
    return s;
}
inline std::string toLowerAscii(std::string s) {
    for (auto& c : s) if (c >= 'A' && c <= 'Z') c = char(c - 'A' + 'a');
    return s;
}
inline bool iequals(std::string_view a, std::string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i) {
        auto x = a[i], y = b[i];
        if (x >= 'A' && x <= 'Z') x = char(x - 'A' + 'a');
        if (y >= 'A' && y <= 'Z') y = char(y - 'A' + 'a');
        if (x != y) return false;
    }
    return true;
}
inline bool startsWith(std::string_view s, std::string_view p) { return s.substr(0, p.size()) == p; }
inline bool endsWith(std::string_view s, std::string_view p) {
    return s.size() >= p.size() && s.substr(s.size() - p.size()) == p;
}
inline std::vector<std::string> split(std::string_view s, char sep) {
    std::vector<std::string> out;
    size_t start = 0;
    for (;;) {
        auto pos = s.find(sep, start);
        out.emplace_back(s.substr(start, pos == std::string_view::npos ? std::string_view::npos : pos - start));
        if (pos == std::string_view::npos) break;
        start = pos + 1;
    }
    return out;
}
inline std::string join(const std::vector<std::string>& parts, std::string_view sep) {
    std::string out;
    for (size_t i = 0; i < parts.size(); ++i) {
        if (i) out += sep;
        out += parts[i];
    }
    return out;
}
/// A kind of package in a sentence: "a .deb", "an .rpm".
inline std::string aPackage(std::string_view extension) { return (extension == "rpm" ? "an ." : "a .") + std::string(extension); }
inline std::string replaceAll(std::string s, std::string_view from, std::string_view to) {
    if (from.empty()) return s;
    size_t pos = 0;
    while ((pos = s.find(from, pos)) != std::string::npos) {
        s.replace(pos, from.size(), to);
        pos += to.size();
    }
    return s;
}

/// `s` as the text of a `//` comment: what ends a line in JavaScript (LF, CR, U+2028, U+2029), and any other control
/// character, becomes a space. A string of a package or a practice in a comment must
/// not go on as code.
inline std::string commentText(std::string_view s) {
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

/// `s` for the terminal: a control character (an escape sequence would let a package write over other lines, or change the
/// title of the window) becomes its JSON escape, \u001b. `lines`: line feeds and tabs stay.
std::string printable(std::string_view s, bool lines = false);

#if defined(_WIN32)
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

/// Whether Windows takes the file name `part` as a device, in every folder and with any extension: NUL, con.txt, COM1.
bool isDeviceName(std::string_view part);

/// Whether `path`, with "/" between its parts and made of names of a package, is below the folder it is joined to: no part
/// is empty (so it is not absolute), "." or "..". On Windows, also no part has a "\" or ":", or only dots and spaces, which
/// are dropped there, and no part is a device (isDeviceName).
inline bool isPathBelow(std::string_view path, bool windows) {
    for (auto& part : split(path, '/')) {
        if (part.empty() || part == "." || part == "..") return false;
        if (windows && (part.find_first_of("\\:") != std::string::npos || part.find_first_not_of(". ") == std::string::npos)) return false;
        if (windows && isDeviceName(part)) return false;
    }
    return true;
}

/// Identifier rules from the Windows Installer "Identifier" column data type:
/// letters, digits, underscores and periods; must start with a letter or underscore.
inline bool isMsiIdentifier(std::string_view s) {
    if (s.empty() || s.size() > 72) return false;
    auto isAlpha = [](char c) { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z'); };
    if (!(isAlpha(s[0]) || s[0] == '_')) return false;
    for (char c : s)
        if (!(isAlpha(c) || (c >= '0' && c <= '9') || c == '_' || c == '.')) return false;
    return true;
}

/// Turns arbitrary text into a valid Identifier (see isMsiIdentifier).
inline std::string toMsiIdentifier(std::string_view s) {
    std::string out;
    for (char c : s) {
        bool ok = (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || (c >= '0' && c <= '9') || c == '_' || c == '.';
        out += ok ? c : '_';
    }
    if (out.empty() || !((out[0] >= 'a' && out[0] <= 'z') || (out[0] >= 'A' && out[0] <= 'Z') || out[0] == '_'))
        out.insert(out.begin(), '_');
    return out;
}

/// How many characters to add, remove or replace to get from one text to the other, ignoring case: for "did you mean".
size_t editDistance(const std::string& a, const std::string& b);

/// Quotes a string for JSON output.
std::string jsonQuote(std::string_view s);

} // namespace kompou
