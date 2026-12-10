# The code page corrections of the Win32 compatibility layer.
#
# kompou decides whether a text fits the package's code page with WideCharToMultiByte(WC_NO_BEST_FIT_CHARS)
# (src/core/Text.cpp, representable(); KOMPOU3001). On macOS and Linux the backend's converter (encoding_rs, iconv)
# answers instead of Windows, and it takes some characters Windows does not, or writes other bytes for them. Those
# characters are listed in porting/common/data/codepages-<converter>.tsv, and the layer answers "not representable"
# for them (winapi/src/Text.cpp), so kompou stops with KOMPOU3001 where it would write bytes Windows would not.
# Characters only Windows takes (the private use area and such) are left alone: kompou is only stricter there.
#
# The reference is Microsoft's tables (unicode.org, WindowsBestFit): on the Windows CI of Phase 0 they agreed with
# Windows' own conversion in all 14 code pages. The same round-trip rule as porting/phase0/codepages/winlist.py.
#
#   python3 -I codepages.py <kompou_codepage_list> <codepages-<converter>.tsv> <dir for the tables> [--write]
#   python -I codepages.py --windows <dir for the tables>      (on Windows: the tables against Windows itself)
#
# Downloads the tables into the directory when they are not there (their SHA-256 is pinned below). Then, for every
# code page: the converter alone (kompou_codepage_list --raw) against the table gives the corrections, which must be
# those of the .tsv (--write: writes them instead); and the layer with the corrections (kompou_codepage_list) must take
# no character the table does not, and write the table's bytes. Exit code 1 on a difference.
import hashlib
import os
import subprocess
import sys
import urllib.request

URL = "https://www.unicode.org/Public/MAPPINGS/VENDORS/MICSFT/WindowsBestFit/bestfit%d.txt"
TABLES = {  # code page -> SHA-256 of bestfitNNN.txt (downloaded 2026-12-09)
    874: "663f43ca662e037c4534cb16298b560f29ce29c27b49b3589601ec3d97dd89fd",
    932: "2614cfea35c3c86c41d33198793a84ca44edee3cf0ee0013a61a43fba4ece331",
    936: "e5070a2d6ad26619f5872ddbe64d3381c11620af5adbb04cda0f0abb1a91fdae",
    949: "50e13b60ea8fda66a8223ecc85270e0f182303222244e2345d3d57f3e839d20a",
    950: "cf8c23389a42a226ea707f7ec32c665556d1fc3364db25bd765ce64d54eaee2a",
    1250: "cef9f171e67b09445bcb3f9ffccdc89418250ff825f1bd2d29a92d2074d7a53b",
    1251: "59ec85612ff908d9da0e877893c935941e56b13a2882b4fb9c9599be3d1ce4e7",
    1252: "72ea23c939c5b26fae7aded0207b327e2f3902d7d3c168d7087f5cfc38ee76a9",
    1253: "ea80c442aff7f09b36da6335f85f8e527f51c146beeb9825ec00d1b6ca99a99e",
    1254: "3d02512087634dc493b720992b590277736ffb2d5b0b665d69b6b9727e2c361a",
    1255: "fdd4bdda74f6571d89171b0070ac052cd3714c395dc3d1799bcd5e4a4da6f83a",
    1256: "745c447ada04a838da8bea406c13f446c7453b6371e8c6c7863a632443d56007",
    1257: "b8c5d7f3b8c25c3d5625d44dd3d6ee7a06e652ddf77373d050282c1cb7517366",
    1258: "5d52a9357b7d6b5b5014ed5a51be0ff9809b0c33625793d2a4feaf502e0682f1",
}
HEADER = "codepage\tcode_point\tkind"


def table(directory, cp):
    path = os.path.join(directory, "bestfit%d.txt" % cp)
    if not os.path.exists(path):
        with urllib.request.urlopen(URL % cp, timeout=60) as r:
            data = r.read()
        with open(path, "wb") as f:
            f.write(data)
    data = open(path, "rb").read()
    if hashlib.sha256(data).hexdigest() != TABLES[cp]:
        sys.exit("%s: not the pinned table (SHA-256 %s)" % (path, hashlib.sha256(data).hexdigest()))
    return bestfit(data)


def bestfit(data):
    """The characters (>= U+0080) the table maps to bytes that map back to them: Windows' round trip."""
    sec = ""
    lead = 0
    mb = {}
    wc = {}
    for raw in data.split(b"\n"):
        line = raw.decode("latin-1")
        up = line.strip().upper()
        kw = (up.split() or [""])[0]
        if kw == "MBTABLE":
            sec = "mb"
            continue
        if kw == "WCTABLE":
            sec = "wc"
            continue
        if kw == "DBCSTABLE":
            sec = "dbcs"
            lead = int(up.split("0X")[1][:2], 16)
            continue
        # "0xe0 0xfc ;Lead Byte Range" lines of DBCSRANGE can sit between the DBCSTABLEs.
        if kw in ("CODEPAGE", "CPINFO", "DBCSRANGE", "ENDCODEPAGE") or "LEAD BYTE RANGE" in up:
            sec = ""
            continue
        f = line.split(";")[0].split()
        if len(f) < 2:
            continue
        try:
            a = int(f[0], 16)
            b = int(f[1], 16)
        except ValueError:
            continue
        if sec == "mb":
            mb[bytes([a])] = b
        elif sec == "dbcs":
            mb[bytes([lead, a])] = b
        elif sec == "wc":
            wc[a] = bytes([b >> 8, b & 255]) if b > 255 else bytes([b])
    return {u: b for u, b in wc.items() if u >= 0x80 and mb.get(b) == u}


def listing(tool, cp, raw):
    args = [tool] + (["--raw"] if raw else []) + [str(cp)]
    out = subprocess.run(args, check=True, capture_output=True, text=True).stdout
    result = {}
    for line in out.splitlines():
        u, h = line.split()
        result[int(u[2:], 16)] = bytes.fromhex(h)
    return result


def windows_listing(cp):
    """What Windows round-trips with WC_NO_BEST_FIT_CHARS (porting/phase0/codepages/winlist.py)."""
    import ctypes
    from ctypes import wintypes
    k32 = ctypes.WinDLL("kernel32", use_last_error=True)
    k32.WideCharToMultiByte.argtypes = [wintypes.UINT, wintypes.DWORD, wintypes.LPCWSTR, ctypes.c_int,
                                        ctypes.c_char_p, ctypes.c_int, ctypes.c_char_p, ctypes.POINTER(wintypes.BOOL)]
    k32.MultiByteToWideChar.argtypes = [wintypes.UINT, wintypes.DWORD, ctypes.c_char_p, ctypes.c_int,
                                        wintypes.LPWSTR, ctypes.c_int]
    out = ctypes.create_string_buffer(8)
    back = ctypes.create_unicode_buffer(4)
    result = {}
    for u in range(0x80, 0x10000):
        if 0xD800 <= u <= 0xDFFF:
            continue
        used = wintypes.BOOL(0)
        n = k32.WideCharToMultiByte(cp, 0x400, chr(u), 1, out, 8, None, ctypes.byref(used))  # WC_NO_BEST_FIT_CHARS
        if n <= 0 or used.value:
            continue
        m = k32.MultiByteToWideChar(cp, 0, out.raw[:n], n, back, 4)
        if m == 1 and ord(back[0]) == u:
            result[u] = out.raw[:n]
    return result


def windows(directory):
    """The tables against Windows: the same characters, the same bytes (Phase 0 found them equal in all 14)."""
    failed = False
    for cp in sorted(TABLES):
        reference = table(directory, cp)
        actual = windows_listing(cp)
        only_table = sorted(u for u in reference if u not in actual)
        only_windows = sorted(u for u in actual if u not in reference)
        different = sorted(u for u in reference if u in actual and reference[u] != actual[u])
        bad = only_table or only_windows or different
        fmt = lambda s: " ".join("U+%04X" % u for u in s[:12]) + (" ..." if len(s) > 12 else "")
        print("%5d: %s" % (cp, "the table is what Windows does" if not bad else
                           "table only %d [%s], Windows only %d [%s], different bytes %d [%s]" % (
                               len(only_table), fmt(only_table), len(only_windows), fmt(only_windows),
                               len(different), fmt(different))))
        failed = failed or bool(bad)
    sys.exit(1 if failed else 0)


def corrections(reference, converter):
    """What only the converter takes, and what it writes other bytes for."""
    fixes = {}
    for u, b in converter.items():
        if u not in reference:
            fixes[u] = "converter_only"
        elif reference[u] != b:
            fixes[u] = "different_bytes"
    return fixes


def main():
    if len(sys.argv) == 3 and sys.argv[1] == "--windows":
        os.makedirs(sys.argv[2], exist_ok=True)
        windows(sys.argv[2])
    args = [a for a in sys.argv[1:] if a != "--write"]
    write = "--write" in sys.argv[1:]
    if len(args) != 3:
        sys.exit("usage: codepages.py <kompou_codepage_list> <codepages-<converter>.tsv> <dir for the tables> [--write]")
    tool, tsv, directory = args
    os.makedirs(directory, exist_ok=True)
    lines = []
    failed = False
    for cp in sorted(TABLES):
        reference = table(directory, cp)
        fixes = corrections(reference, listing(tool, cp, raw=True))
        lines += ["%d\tU+%04X\t%s" % (cp, u, fixes[u]) for u in sorted(fixes)]
        corrected = corrections(reference, listing(tool, cp, raw=False))
        print("%5d: %4d corrections (%d converter only, %d different bytes); with them: %s" % (
            cp, len(fixes), sum(1 for k in fixes.values() if k == "converter_only"),
            sum(1 for k in fixes.values() if k == "different_bytes"),
            "agrees with the table" if not corrected else
            "DIFFERS in %d characters (%s)" % (len(corrected), " ".join("U+%04X" % u for u in sorted(corrected)[:12]))))
        failed = failed or bool(corrected)
    text = HEADER + "\n" + "".join(l + "\n" for l in lines)
    if write:
        with open(tsv, "w", newline="\n") as f:
            f.write(text)
        print("wrote %s (%d corrections)" % (tsv, len(lines)))
    else:
        committed = open(tsv, encoding="ascii").read() if os.path.exists(tsv) else ""
        if committed != text:
            print("%s is not what the converter needs now: run with --write and commit the result" % tsv)
            failed = True
    sys.exit(1 if failed else 0)


main()
