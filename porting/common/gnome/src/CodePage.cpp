// The gnome backend: the code page conversion of the Win32 compatibility layer (every code page but UTF-8;
// Internal.h) with iconv, the converter libmsi writes the database strings with (GLib's g_convert is iconv:
// the system's on macOS, glibc's on Linux). The corrections that make
// iconv answer as Windows does are winapi/src/Text.cpp's (porting/common/data/codepages-iconv-<os>.tsv).
//
// Within what the root uses: MultiByteToWideChar with 0 or MB_ERR_INVALID_CHARS, WideCharToMultiByte with
// WC_NO_BEST_FIT_CHARS (Windows' best-fit mapping is not implemented) and the default character '?'. A character is
// representable when it converts and converts back to itself (the rule of porting/common/tools/codepages.py), so an
// iconv that substitutes or transliterates silently does not make kompou accept it.
#include "Internal.h"

#include <iconv.h>

#include <cerrno>
#include <cstring>
#include <cwchar>
#include <mutex>
#include <string>

namespace {

static_assert(sizeof(wchar_t) == 4, "wide strings are UTF-32 on macOS / Linux");

bool supported(UINT cp) {
    switch (cp) {
    case 874: case 932: case 936: case 949: case 950:
    case 1250: case 1251: case 1252: case 1253: case 1254: case 1255: case 1256: case 1257: case 1258: return true;
    default: return false;
    }
}

/// The pair of converters of a code page, opened once (iconv_t is not thread-safe: calls are serialized).
struct Converters {
    iconv_t to = iconv_t(-1);    // UTF-32LE -> CPnnn
    iconv_t from = iconv_t(-1);  // CPnnn -> UTF-32LE
};

std::mutex g_lock;

Converters* converters(UINT cp) {
    static Converters table[1259];
    Converters& c = table[cp];
    if (c.to == iconv_t(-1)) {
        std::string name = "CP" + std::to_string(cp);
        c.to = iconv_open(name.c_str(), "UTF-32LE");
        c.from = iconv_open("UTF-32LE", name.c_str());
        if (c.to == iconv_t(-1) || c.from == iconv_t(-1)) return nullptr;
    }
    return &c;
}

/// Converts the bytes of one character; false when iconv cannot.
bool run(iconv_t cd, const char* in, size_t inLength, std::string& out) {
    char buffer[16];
    char* ip = const_cast<char*>(in);
    char* op = buffer;
    size_t il = inLength, ol = sizeof buffer;
    iconv(cd, nullptr, nullptr, nullptr, nullptr);
    if (iconv(cd, &ip, &il, &op, &ol) == size_t(-1) || il != 0) return false;
    if (iconv(cd, nullptr, nullptr, &op, &ol) == size_t(-1)) return false;
    out.assign(buffer, sizeof buffer - ol);
    return true;
}

std::string utf32le(char32_t c) {
    std::string s(4, '\0');
    for (int i = 0; i < 4; ++i) s[size_t(i)] = char((c >> (8 * i)) & 0xFF);
    return s;
}

template <class C>
int copyOut(const std::basic_string<C>& value, C* out, int outLength) {
    if (outLength == 0) return int(value.size());
    if (value.size() > size_t(outLength)) {
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return 0;
    }
    std::memcpy(out, value.data(), value.size() * sizeof(C));
    return int(value.size());
}

} // namespace

extern "C" {

int winapi_backend_multibyte_to_wide(UINT codePage, DWORD flags, LPCCH multiByte, int multiByteLength, LPWSTR wide,
                                     int wideLength) {
    if (flags & ~DWORD(MB_ERR_INVALID_CHARS)) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_lock);
    Converters* c = supported(codePage) ? converters(codePage) : nullptr;
    if (!c) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    size_t n = multiByteLength == -1 ? std::strlen(multiByte) + 1 : size_t(multiByteLength);
    std::wstring out;
    for (size_t i = 0; i < n;) {
        auto b = static_cast<unsigned char>(multiByte[i]);
        if (b < 0x80) {  // ASCII is the same in every code page here
            out += wchar_t(b);
            ++i;
            continue;
        }
        size_t length = IsDBCSLeadByteEx(codePage, BYTE(b)) && i + 1 < n ? 2 : 1;
        std::string u;
        if (!run(c->from, multiByte + i, length, u) || u.size() != 4) {
            if (flags & MB_ERR_INVALID_CHARS) {
                SetLastError(ERROR_NO_UNICODE_TRANSLATION);
                return 0;
            }
            out += wchar_t(0xFFFD);
            i += 1;
            continue;
        }
        char32_t cp = char32_t(static_cast<unsigned char>(u[0])) | char32_t(static_cast<unsigned char>(u[1])) << 8 |
                      char32_t(static_cast<unsigned char>(u[2])) << 16 | char32_t(static_cast<unsigned char>(u[3])) << 24;
        out += wchar_t(cp);
        i += length;
    }
    return copyOut(out, wide, wideLength);
}

int winapi_backend_wide_to_multibyte(UINT codePage, DWORD flags, LPCWCH wide, int wideLength, LPSTR multiByte,
                                     int multiByteLength, LPCCH defaultChar, LPBOOL usedDefaultChar) {
    if (flags != WC_NO_BEST_FIT_CHARS) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    if (defaultChar) {  // only the code page's own default character ('?')
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    std::lock_guard<std::mutex> lock(g_lock);
    Converters* c = supported(codePage) ? converters(codePage) : nullptr;
    if (!c) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    size_t n = wideLength == -1 ? std::wcslen(wide) + 1 : size_t(wideLength);
    std::string out;
    bool used = false;
    for (size_t i = 0; i < n; ++i) {
        char32_t ch = char32_t(wide[i]);
        if (ch < 0x80) {
            out += char(ch);
            continue;
        }
        std::string in = utf32le(ch), bytes, back;
        if (ch <= 0x10FFFF && !(ch >= 0xD800 && ch <= 0xDFFF) && run(c->to, in.data(), in.size(), bytes) &&
            !bytes.empty() && run(c->from, bytes.data(), bytes.size(), back) && back == in) {
            out += bytes;
        } else {
            out += '?';
            used = true;
        }
    }
    if (usedDefaultChar) *usedDefaultChar = used ? TRUE : FALSE;
    return copyOut(out, multiByte, multiByteLength);
}

} // extern "C"
