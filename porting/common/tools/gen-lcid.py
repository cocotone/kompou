"""The culture table of the Win32 compatibility layer: what LocaleNameToLCID, LCIDToLocaleName and GetLocaleInfoEx
answer on Windows for the questions src/ir/Localization.cpp asks. Windows
only; .github/workflows/cahosts.yml (called by test.yml and the release workflows) runs it and compares the result with
porting/common/data/lcid.tsv.

    python -I gen-lcid.py <out.tsv>

One line per locale that EnumSystemLocalesEx(LOCALE_ALL) lists, sorted by name, tab-separated, LF line ends:
    name        the locale name as Windows lists it
    lcid        LocaleNameToLCID(name, 0), hexadecimal (0x1000 is LOCALE_CUSTOM_UNSPECIFIED)
    neutral     GetLocaleInfoEx(name, LOCALE_INEUTRAL): "1" for a language without a region
    lcid_name   LCIDToLocaleName(lcid, 0): the name Windows gives back for the LCID (empty when it fails)
    ansi_cp     GetLocaleInfoEx(name, LOCALE_IDEFAULTANSICODEPAGE | LOCALE_RETURN_NUMBER); 0 for a Unicode-only locale
"""

import ctypes
import sys
from ctypes import wintypes

k32 = ctypes.WinDLL("kernel32", use_last_error=True)

LOCALE_ALL = 0
LOCALE_INEUTRAL = 0x00000071
LOCALE_IDEFAULTANSICODEPAGE = 0x00001004
LOCALE_RETURN_NUMBER = 0x20000000
LOCALE_NAME_MAX_LENGTH = 85

ENUMPROC = ctypes.WINFUNCTYPE(wintypes.BOOL, wintypes.LPWSTR, wintypes.DWORD, wintypes.LPARAM)
k32.EnumSystemLocalesEx.argtypes = [ENUMPROC, wintypes.DWORD, wintypes.LPARAM, wintypes.LPVOID]
k32.LocaleNameToLCID.argtypes = [wintypes.LPCWSTR, wintypes.DWORD]
k32.LocaleNameToLCID.restype = wintypes.DWORD
k32.LCIDToLocaleName.argtypes = [wintypes.DWORD, wintypes.LPWSTR, ctypes.c_int, wintypes.DWORD]
k32.GetLocaleInfoEx.argtypes = [wintypes.LPCWSTR, wintypes.DWORD, wintypes.LPVOID, ctypes.c_int]


def info_text(name, lctype):
    buf = ctypes.create_unicode_buffer(16)
    if not k32.GetLocaleInfoEx(name, lctype, buf, 16):
        sys.exit(f"GetLocaleInfoEx({name}, 0x{lctype:x}) failed: {ctypes.get_last_error()}")
    return buf.value


def info_number(name, lctype):
    value = wintypes.DWORD(0)
    if not k32.GetLocaleInfoEx(name, lctype | LOCALE_RETURN_NUMBER, ctypes.byref(value), 2):
        sys.exit(f"GetLocaleInfoEx({name}, 0x{lctype:x}) failed: {ctypes.get_last_error()}")
    return value.value


def main():
    if len(sys.argv) != 2:
        sys.exit("usage: python -I gen-lcid.py <out.tsv>")
    names = []
    callback = ENUMPROC(lambda name, flags, _: names.append(name) or True)
    if not k32.EnumSystemLocalesEx(callback, LOCALE_ALL, 0, None):
        sys.exit(f"EnumSystemLocalesEx failed: {ctypes.get_last_error()}")
    lines = ["name\tlcid\tneutral\tlcid_name\tansi_cp"]
    for name in sorted(set(n for n in names if n)):
        lcid = k32.LocaleNameToLCID(name, 0)
        back = ctypes.create_unicode_buffer(LOCALE_NAME_MAX_LENGTH)
        back_name = back.value if lcid and k32.LCIDToLocaleName(lcid, back, LOCALE_NAME_MAX_LENGTH, 0) else ""
        lines.append(f"{name}\t0x{lcid:04x}\t{info_text(name, LOCALE_INEUTRAL)}\t{back_name}\t"
                     f"{info_number(name, LOCALE_IDEFAULTANSICODEPAGE)}")
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")
    print(f"{len(lines) - 1} locales")


main()
