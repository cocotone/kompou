// Lists the characters (BMP, >= U+0080) that a code page round-trips with WC_NO_BEST_FIT_CHARS, as
// "U+XXXX hexbytes" lines: the rule of src/core/Text.cpp (representable()) and the format of
// porting/phase0/codepages/winlist.py, which lists what Windows does. porting/common/tools/codepages.py compares the
// list with Microsoft's tables (WindowsBestFit) and writes the corrections.
//
//   kompou_codepage_list <code page>          through the compatibility layer, with the corrections
//   kompou_codepage_list --raw <code page>    the backend's converter alone, without them
#include <windows.h>

#include "../winapi/src/Internal.h"

#include <cstdio>
#include <cstdlib>
#include <cstring>

int main(int argc, char** argv) {
    bool raw = argc == 3 && std::strcmp(argv[1], "--raw") == 0;
    if (argc != 2 && !raw) {
        std::fprintf(stderr, "usage: kompou_codepage_list [--raw] <code page>\n");
        return 2;
    }
    UINT cp = UINT(std::strtoul(argv[argc - 1], nullptr, 10));
    for (unsigned u = 0x80; u <= 0xFFFF; ++u) {
        if (u >= 0xD800 && u <= 0xDFFF) continue;
        wchar_t w = wchar_t(u);
        char bytes[8];
        BOOL used = FALSE;
        int n = raw ? winapi_backend_wide_to_multibyte(cp, WC_NO_BEST_FIT_CHARS, &w, 1, bytes, sizeof bytes, nullptr, &used)
                    : WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, &w, 1, bytes, sizeof bytes, nullptr, &used);
        if (n <= 0 && GetLastError() == ERROR_INVALID_PARAMETER) {
            std::fprintf(stderr, "kompou_codepage_list: code page %u is not supported\n", cp);
            return 1;
        }
        if (n <= 0 || used) continue;
        wchar_t back[4];
        int m = raw ? winapi_backend_multibyte_to_wide(cp, 0, bytes, n, back, 4)
                    : MultiByteToWideChar(cp, 0, bytes, n, back, 4);
        if (m != 1 || back[0] != w) continue;
        std::printf("U+%04X ", u);
        for (int i = 0; i < n; ++i) std::printf("%02x", unsigned(static_cast<unsigned char>(bytes[i])));
        std::printf("\n");
    }
    return 0;
}
