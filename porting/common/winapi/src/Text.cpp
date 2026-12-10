// Win32 compatibility layer: MultiByteToWideChar / WideCharToMultiByte for UTF-8, and the hand-off of every other code
// page to the backend (Internal.h), with the corrections that make WideCharToMultiByte answer as Windows does:
// a character the backend's converter takes and Windows does not, or
// writes other bytes for, is not representable (the default character, usedDefaultChar TRUE). The list is generated
// from porting/common/data/codepages-<converter>.tsv (porting/common/tools/codepages.py). MultiByteToWideChar is not
// corrected: the root reads other code pages only in msi/Preview.cpp (Phase 5).
//
// Wide strings are UTF-32 here (wchar_t is 32 bits on macOS / Linux): one wchar_t per code point. The root converts
// at the API boundary only (core/Text.cpp widen / narrow) and does not look at the units, except Preview.cpp, which
// skips UTF-16 low surrogates while breaking lines; with UTF-32 there are none, so that check never fires.
#include "Internal.h"

#include <algorithm>
#include <cstdint>
#include <string>
#include <vector>

extern "C" {
extern const unsigned winapi_codepage_corrections[];
extern const size_t winapi_codepage_correction_count;
}

namespace {

bool needsCorrection(UINT codePage, wchar_t c) {
    if (codePage > 0xFFFF || uint32_t(c) < 0x80 || uint32_t(c) > 0xFFFF) return false;
    unsigned key = unsigned(codePage) << 16 | unsigned(c);
    const unsigned* end = winapi_codepage_corrections + winapi_codepage_correction_count;
    return std::binary_search(winapi_codepage_corrections, end, key);
}

constexpr char32_t kReplacement = 0xFFFD;

bool isSurrogate(char32_t c) { return c >= 0xD800 && c <= 0xDFFF; }

/// Decodes UTF-8. Returns false at the first invalid sequence when `strict`; otherwise each maximal invalid subpart
/// becomes U+FFFD (Unicode's recommended practice, which Windows follows).
bool decodeUtf8(const unsigned char* s, size_t n, bool strict, std::vector<char32_t>& out) {
    size_t i = 0;
    while (i < n) {
        unsigned char b = s[i];
        if (b < 0x80) {
            out.push_back(b);
            ++i;
            continue;
        }
        int need = 0;
        char32_t cp = 0;
        unsigned char lo = 0x80, hi = 0xBF;  // allowed range of the second byte
        if (b >= 0xC2 && b <= 0xDF) {
            need = 1;
            cp = b & 0x1F;
        } else if (b >= 0xE0 && b <= 0xEF) {
            need = 2;
            cp = b & 0x0F;
            if (b == 0xE0) lo = 0xA0;
            if (b == 0xED) hi = 0x9F;  // no surrogates
        } else if (b >= 0xF0 && b <= 0xF4) {
            need = 3;
            cp = b & 0x07;
            if (b == 0xF0) lo = 0x90;
            if (b == 0xF4) hi = 0x8F;  // up to U+10FFFF
        } else {
            if (strict) return false;
            out.push_back(kReplacement);
            ++i;
            continue;
        }
        size_t j = i + 1;
        bool ok = true;
        for (int k = 0; k < need; ++k, ++j) {
            unsigned char c = j < n ? s[j] : 0;
            unsigned char l = k == 0 ? lo : 0x80, h = k == 0 ? hi : 0xBF;
            if (j >= n || c < l || c > h) {
                ok = false;
                break;
            }
            cp = (cp << 6) | (c & 0x3F);
        }
        if (!ok) {
            if (strict) return false;
            out.push_back(kReplacement);
            i = j;  // the maximal subpart: the lead byte and the valid continuation bytes after it
            continue;
        }
        out.push_back(cp);
        i = j;
    }
    return true;
}

/// Code points of a wide string: surrogate pairs combined, lone surrogates and out-of-range values replaced.
std::vector<char32_t> codePoints(const wchar_t* s, size_t n) {
    std::vector<char32_t> out;
    out.reserve(n);
    for (size_t i = 0; i < n; ++i) {
        auto c = static_cast<char32_t>(s[i]);
        if (c >= 0xD800 && c <= 0xDBFF && i + 1 < n) {
            auto d = static_cast<char32_t>(s[i + 1]);
            if (d >= 0xDC00 && d <= 0xDFFF) {
                out.push_back(0x10000 + ((c - 0xD800) << 10) + (d - 0xDC00));
                ++i;
                continue;
            }
        }
        out.push_back(isSurrogate(c) || c > 0x10FFFF ? kReplacement : c);
    }
    return out;
}

void appendUtf8(char32_t c, std::string& out) {
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | (c >> 6));
        out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += char(0xE0 | (c >> 12));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    } else {
        out += char(0xF0 | (c >> 18));
        out += char(0x80 | ((c >> 12) & 0x3F));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
}

} // namespace

namespace winapi {

std::wstring toWide(std::string_view utf8) {
    std::vector<char32_t> cps;
    decodeUtf8(reinterpret_cast<const unsigned char*>(utf8.data()), utf8.size(), false, cps);
    return std::wstring(cps.begin(), cps.end());
}

std::string toUtf8(std::wstring_view wide) {
    std::string out;
    for (char32_t c : codePoints(wide.data(), wide.size())) appendUtf8(c, out);
    return out;
}

std::string pathToUtf8(LPCWSTR path) { return path ? toUtf8(path) : std::string(); }

} // namespace winapi

extern "C" {

int WINAPI MultiByteToWideChar(UINT codePage, DWORD flags, LPCCH multiByte, int multiByteLength, LPWSTR wide,
                               int wideLength) {
    if (!multiByte || multiByteLength == 0 || multiByteLength < -1 || wideLength < 0 || (wideLength > 0 && !wide)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (codePage != CP_UTF8)
        return winapi_backend_multibyte_to_wide(codePage, flags, multiByte, multiByteLength, wide, wideLength);
    if (flags & ~DWORD(MB_ERR_INVALID_CHARS)) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    size_t n = multiByteLength == -1 ? std::char_traits<char>::length(multiByte) + 1 : size_t(multiByteLength);
    std::vector<char32_t> cps;
    if (!decodeUtf8(reinterpret_cast<const unsigned char*>(multiByte), n, (flags & MB_ERR_INVALID_CHARS) != 0, cps)) {
        SetLastError(ERROR_NO_UNICODE_TRANSLATION);
        return 0;
    }
    if (wideLength == 0) return int(cps.size());
    if (cps.size() > size_t(wideLength)) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    for (size_t i = 0; i < cps.size(); ++i) wide[i] = wchar_t(cps[i]);
    return int(cps.size());
}

int WINAPI WideCharToMultiByte(UINT codePage, DWORD flags, LPCWCH wide, int wideLength, LPSTR multiByte,
                               int multiByteLength, LPCCH defaultChar, LPBOOL usedDefaultChar) {
    if (!wide || wideLength == 0 || wideLength < -1 || multiByteLength < 0 || (multiByteLength > 0 && !multiByte)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (codePage != CP_UTF8) {
        size_t n = wideLength == -1 ? std::char_traits<wchar_t>::length(wide) + 1 : size_t(wideLength);
        std::wstring corrected;
        for (size_t i = 0; i < n; ++i)
            if (needsCorrection(codePage, wide[i])) {
                if (corrected.empty()) corrected.assign(wide, n);
                corrected[i] = L'?';  // the default character of every code page the root uses
            }
        if (corrected.empty())
            return winapi_backend_wide_to_multibyte(codePage, flags, wide, wideLength, multiByte, multiByteLength,
                                                    defaultChar, usedDefaultChar);
        int r = winapi_backend_wide_to_multibyte(codePage, flags, corrected.data(), int(corrected.size()), multiByte,
                                                 multiByteLength, defaultChar, usedDefaultChar);
        if (r > 0 && usedDefaultChar) *usedDefaultChar = TRUE;
        return r;
    }
    // As on Windows: UTF-8 has no default character and no best-fit mapping.
    if (defaultChar || usedDefaultChar) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    if (flags != 0) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    size_t n = wideLength == -1 ? std::char_traits<wchar_t>::length(wide) + 1 : size_t(wideLength);
    std::string out;
    for (char32_t c : codePoints(wide, n)) appendUtf8(c, out);
    if (multiByteLength == 0) return int(out.size());
    if (out.size() > size_t(multiByteLength)) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    out.copy(multiByte, out.size());
    return int(out.size());
}

// The lead byte ranges of the DBCS code pages (their CPINFO, the same on every backend); the single-byte code pages
// and UTF-8 have none.
BOOL WINAPI IsDBCSLeadByteEx(UINT codePage, BYTE b) {
    switch (codePage) {
    case 932: return (b >= 0x81 && b <= 0x9F) || (b >= 0xE0 && b <= 0xFC);
    case 936:
    case 949:
    case 950: return b >= 0x81 && b <= 0xFE;
    case CP_UTF8:
    case 874:
    case 1250: case 1251: case 1252: case 1253: case 1254: case 1255: case 1256: case 1257: case 1258: return FALSE;
    default: SetLastError(ERROR_INVALID_PARAMETER); return FALSE;
    }
}

} // extern "C"
