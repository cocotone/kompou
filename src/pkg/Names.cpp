#include "pkg/Names.h"

#include <algorithm>
#include <cstdint>
#include <iterator>

namespace kompou::pkg {

namespace {

struct NameMapping {
    uint32_t codePoint;
    uint16_t offset;
    uint8_t length;
};
struct CombiningClass {
    uint32_t first, last;
    uint8_t value;
};
#include "pkg/NameTable.inc"

template <size_t N>
bool append(std::u32string& out, const NameMapping (&table)[N], char32_t c) {
    auto it = std::lower_bound(std::begin(table), std::end(table), c, [](const NameMapping& m, char32_t cp) { return m.codePoint < cp; });
    if (it == std::end(table) || it->codePoint != c) return false;
    out.append(kNamePool + it->offset, it->length);
    return true;
}

int combiningClass(char32_t c) {
    if (c < kClasses[0].first) return 0;
    auto it = std::lower_bound(std::begin(kClasses), std::end(kClasses), c, [](const CombiningClass& r, char32_t cp) { return r.last < cp; });
    return it != std::end(kClasses) && it->first <= c ? it->value : 0;
}

/// Puts the marks after each letter into the order of their classes.
void orderMarks(std::u32string& s) {
    for (size_t i = 0; i < s.size();) {
        size_t end = i;
        while (end < s.size() && combiningClass(s[end]) != 0) ++end;
        std::stable_sort(s.begin() + std::ptrdiff_t(i), s.begin() + std::ptrdiff_t(end),
                         [](char32_t a, char32_t b) { return combiningClass(a) < combiningClass(b); });
        i = end + 1;
    }
}

std::u32string decomposed(const std::string& utf8) {
    std::u32string out;
    auto emit = [&](char32_t c) {
        if (c >= 0xAC00 && c < 0xAC00 + 11172) {  // Hangul syllables (the Unicode standard, 3.12)
            uint32_t s = uint32_t(c) - 0xAC00;
            out += char32_t(0x1100 + s / 588);
            out += char32_t(0x1161 + (s % 588) / 28);
            if (s % 28) out += char32_t(0x11A7 + s % 28);
        } else if (!append(out, kDecompositions, c)) {
            out += c;
        }
    };
    for (size_t i = 0; i < utf8.size();) {
        uint8_t c = uint8_t(utf8[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
        bool ok = n > 0 && i + n <= utf8.size();
        for (size_t k = 1; ok && k < n; ++k) {
            ok = (uint8_t(utf8[i + k]) & 0xC0) == 0x80;
            cp = cp << 6 | (uint8_t(utf8[i + k]) & 0x3F);
        }
        if (ok) emit(char32_t(cp));
        else out += char32_t(0x110000 + c);  // not UTF-8: the byte as it is, equal to no character
        i += ok ? n : 1;
    }
    orderMarks(out);
    return out;
}

} // namespace

std::u32string spellingKey(const std::string& utf8) { return decomposed(utf8); }

std::u32string caseKey(const std::string& utf8) {
    std::u32string out;
    for (char32_t c : decomposed(utf8))
        if (!append(out, kFoldings, c)) out += c;
    orderMarks(out);
    return out;
}

} // namespace kompou::pkg
