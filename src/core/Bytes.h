// Reading binary structures of files from others (core/Inflate, core/CpioReader, pkg/XarReader, dmg/Read, linuxpkg): every access is
// checked against the end of the data, and throws std::runtime_error there. Offsets are 64-bit, as the files have them, so
// that nothing is cut off in a 32-bit kompou.exe.
#pragma once

#include <cstdint>
#include <stdexcept>
#include <string>
#include <string_view>

namespace kompou {

/// `size` bytes of `data` from `at` on.
inline std::string_view bytesAt(std::string_view data, uint64_t at, uint64_t size) {
    if (at > data.size() || size > data.size() - at) throw std::runtime_error("a damaged structure (it ends early)");
    return data.substr(size_t(at), size_t(size));
}

/// The big-endian number in the `size` bytes (up to 8) at `at`.
inline uint64_t bigEndianAt(std::string_view data, uint64_t at, int size) {
    uint64_t v = 0;
    for (char c : bytesAt(data, at, uint64_t(size))) v = v << 8 | uint8_t(c);
    return v;
}

/// Base64 without its white space and padding; other characters are skipped too.
inline std::string base64Decode(std::string_view in) {
    std::string out;
    out.reserve(in.size() / 4 * 3);
    uint32_t bits = 0;
    int count = 0;
    for (char c : in) {
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        bits = bits << 6 | uint32_t(v);
        count += 6;
        if (count >= 8) {
            count -= 8;
            out += char(bits >> count & 0xFF);
        }
    }
    return out;
}

/// Adds the character `cp` in UTF-8. What is no character, such as half of a surrogate pair, becomes U+FFFD.
inline void appendUtf8(std::string& out, uint32_t cp) {
    if (cp > 0x10FFFF || (cp >= 0xD800 && cp < 0xE000)) cp = 0xFFFD;
    if (cp < 0x80) {
        out += char(cp);
        return;
    }
    int more = cp < 0x800 ? 1 : cp < 0x10000 ? 2 : 3;
    out += char((more == 1 ? 0xC0 : more == 2 ? 0xE0 : 0xF0) | cp >> (6 * more));
    while (more--) out += char(0x80 | (cp >> (6 * more) & 0x3F));
}

} // namespace kompou
