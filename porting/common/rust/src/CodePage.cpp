// The rust backend: the code page conversion of the Win32 compatibility layer (every code page but UTF-8; Internal.h)
// with encoding_rs, the converter the msi crate writes the database strings with.
// The corrections that make encoding_rs answer as Windows does are winapi/src/Text.cpp's
// (porting/common/data/codepages-encoding_rs.tsv).
//
// Within what the root uses: MultiByteToWideChar with 0 or MB_ERR_INVALID_CHARS, WideCharToMultiByte with
// WC_NO_BEST_FIT_CHARS (Windows' best-fit mapping is not implemented) and the default character '?'.
#include "Internal.h"
#include "kompou_native.h"

#include <cstring>
#include <cwchar>
#include <string>

namespace {

/// Copies a converted result with the MultiByteToWideChar / WideCharToMultiByte contract.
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

int failFor(int32_t status) {
    SetLastError(status == KOMPOUN_UNSUPPORTED ? ERROR_INVALID_PARAMETER : ERROR_NO_UNICODE_TRANSLATION);
    return 0;
}

} // namespace

extern "C" {

int winapi_backend_multibyte_to_wide(UINT codePage, DWORD flags, LPCCH multiByte, int multiByteLength, LPWSTR wide,
                                     int wideLength) {
    if (flags & ~DWORD(MB_ERR_INVALID_CHARS)) {
        SetLastError(ERROR_INVALID_FLAGS);
        return 0;
    }
    size_t n = multiByteLength == -1 ? std::strlen(multiByte) + 1 : size_t(multiByteLength);
    uint8_t* utf8 = nullptr;
    size_t length = 0;
    int32_t st = kompoun_codepage_decode(int32_t(codePage), reinterpret_cast<const uint8_t*>(multiByte), n,
                                        (flags & MB_ERR_INVALID_CHARS) ? 1 : 0, &utf8, &length);
    if (st != KOMPOUN_OK) return failFor(st);
    std::wstring w = winapi::toWide(std::string_view(reinterpret_cast<const char*>(utf8), length));
    kompoun_free_bytes(utf8, length);
    return copyOut(w, wide, wideLength);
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
    size_t n = wideLength == -1 ? std::wcslen(wide) + 1 : size_t(wideLength);
    std::string text = winapi::toUtf8(std::wstring_view(wide, n));
    uint8_t* bytes = nullptr;
    size_t length = 0;
    uint8_t unmappable = 0;
    int32_t st = kompoun_codepage_encode(int32_t(codePage), text.data(), text.size(), &bytes, &length, &unmappable);
    if (st != KOMPOUN_OK) return failFor(st);
    std::string out(reinterpret_cast<const char*>(bytes), length);
    kompoun_free_bytes(bytes, length);
    if (usedDefaultChar) *usedDefaultChar = unmappable ? TRUE : FALSE;
    return copyOut(out, multiByte, multiByteLength);
}

} // extern "C"
