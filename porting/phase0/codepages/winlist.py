# Lists the characters (BMP, >= U+0080) that Windows round-trips through a code page with
# WC_NO_BEST_FIT_CHARS, as "U+XXXX hexbytes" (the format of ic.c and `msi-probe codepage-list`).
# This is the rule kompou uses (src/core/Text.cpp, representable()). Windows only.
# Usage: python winlist.py <codepage>
import ctypes, sys
from ctypes import wintypes

k32 = ctypes.WinDLL("kernel32", use_last_error=True)
k32.WideCharToMultiByte.argtypes = [wintypes.UINT, wintypes.DWORD, wintypes.LPCWSTR, ctypes.c_int,
                                    ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(wintypes.BOOL)]
k32.MultiByteToWideChar.argtypes = [wintypes.UINT, wintypes.DWORD, ctypes.c_char_p, ctypes.c_int,
                                    wintypes.LPWSTR, ctypes.c_int]
WC_NO_BEST_FIT_CHARS = 0x400
cp = int(sys.argv[1])
out = ctypes.create_string_buffer(8)
back = ctypes.create_unicode_buffer(4)
for u in range(0x80, 0x10000):
    if 0xD800 <= u <= 0xDFFF:
        continue
    used = wintypes.BOOL(0)
    n = k32.WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, chr(u), 1, out, 8, None, ctypes.byref(used))
    if n <= 0 or used.value:
        continue
    m = k32.MultiByteToWideChar(cp, 0, out.raw[:n], n, back, 4)
    if m == 1 and ord(back[0]) == u:
        print("U+%04X %s" % (u, out.raw[:n].hex()))
