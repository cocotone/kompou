"""Writes the stand-in executable of the test plug-ins (tests/macos/plugin/*/Contents/MacOS/Unit): a universal
Mach-O bundle (MH_BUNDLE) for arm64 and x86_64 whose code is one return instruction. It is not a plug-in that a host
could load; it is a Mach-O file that code signing tools accept (rcodesign, codesign), so that the tests can sign it,
read its signature and install it signed.

Each slice: a mach_header_64, __TEXT (one page, with __text at its end), __LINKEDIT (a string table of 8 bytes),
LC_SYMTAB, LC_DYSYMTAB, LC_BUILD_VERSION (macOS 11.0) and LC_UUID. Segments start at 16 KiB pages, as on arm64.
The output is the same bytes every time.

    python3 tests/macos/tools/make-macho.py <output>
"""
import struct
import sys

PAGE = 0x4000
LC_SEGMENT_64, LC_SYMTAB, LC_DYSYMTAB, LC_UUID, LC_BUILD_VERSION = 0x19, 0x2, 0xB, 0x1B, 0x32
MH_MAGIC_64, MH_BUNDLE = 0xFEEDFACF, 8
MH_NOUNDEFS, MH_DYLDLINK, MH_TWOLEVEL = 0x1, 0x4, 0x80
CPU_TYPE_X86_64, CPU_TYPE_ARM64 = 0x01000007, 0x0100000C


def name16(s):
    return s.encode().ljust(16, b"\0")


def slice_bytes(cputype, cpusubtype, code, uuid):
    strtab = b" \0\0\0\0\0\0\0"
    text_section = struct.pack("<16s16sQQIIIIIIII", name16("__text"), name16("__TEXT"), PAGE - len(code), len(code),
                               PAGE - len(code), 2, 0, 0, 0x80000400, 0, 0, 0)
    commands = [
        struct.pack("<II16sQQQQiiII", LC_SEGMENT_64, 72 + 80, name16("__TEXT"), 0, PAGE, 0, PAGE, 5, 5, 1, 0) + text_section,
        struct.pack("<II16sQQQQiiII", LC_SEGMENT_64, 72, name16("__LINKEDIT"), PAGE, PAGE, PAGE, len(strtab), 1, 1, 0, 0),
        struct.pack("<IIIIII", LC_SYMTAB, 24, 0, 0, PAGE, len(strtab)),
        struct.pack("<II18I", LC_DYSYMTAB, 80, *([0] * 18)),
        struct.pack("<IIIIII", LC_BUILD_VERSION, 24, 1, 0x000B0000, 0x000B0000, 0),
        struct.pack("<II16s", LC_UUID, 24, uuid),
    ]
    sizeofcmds = sum(len(c) for c in commands)
    header = struct.pack("<IiiIIIII", MH_MAGIC_64, cputype, cpusubtype, MH_BUNDLE, len(commands), sizeofcmds,
                         MH_NOUNDEFS | MH_DYLDLINK | MH_TWOLEVEL, 0)
    text = (header + b"".join(commands)).ljust(PAGE - len(code), b"\0") + code
    return text + strtab


def main():
    arm64 = slice_bytes(CPU_TYPE_ARM64, 0, struct.pack("<I", 0xD65F03C0), bytes(range(0x10, 0x20)))  # ret
    x86_64 = slice_bytes(CPU_TYPE_X86_64, 3, b"\xc3\x90\x90\x90", bytes(range(0x20, 0x30)))  # ret; nop
    slices = [(CPU_TYPE_X86_64, 3, x86_64), (CPU_TYPE_ARM64, 0, arm64)]
    out = struct.pack(">II", 0xCAFEBABE, len(slices))
    offset = PAGE
    data = b""
    for cputype, subtype, body in slices:
        out += struct.pack(">iiIII", cputype, subtype, offset, len(body), 14)
        data = data.ljust(offset - PAGE, b"\0") + body
        offset = (offset + len(body) + PAGE - 1) // PAGE * PAGE
    out = out.ljust(PAGE, b"\0") + data
    with open(sys.argv[1], "wb") as f:
        f.write(out)


if __name__ == "__main__":
    main()
