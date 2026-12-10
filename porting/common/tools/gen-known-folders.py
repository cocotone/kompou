"""The known folders of the target environment profiles: what
SHGetKnownFolderPath answers on Windows for the folders src/msi/Inspect.cpp asks about, with the user's profile
folder written as C:\\Users\\User (the profiles' user). Windows only (64-bit Python); the porting workflow's Windows job
runs it and compares the result with porting/common/data/known-folders.tsv.

    python -I gen-known-folders.py <out.tsv>

One line per folder, sorted by name, tab-separated, LF line ends: name (FOLDERID_<name>), path.
"""

import ctypes
import os
import sys
import uuid
from ctypes import wintypes

FOLDERS = {
    "AdminTools": "724EF170-A42D-4FEF-9F26-B60E846FBA4F",
    "CommonAdminTools": "D0384E7D-BAC3-4797-8F14-CBA229B392B5",
    "CommonPrograms": "0139D44E-6AFE-49F2-8690-3DAFCAE6FFB8",
    "CommonStartMenu": "A4115719-D62E-491D-AA7C-E74B8BE3B067",
    "CommonStartup": "82A5EA35-D9CD-47C5-9629-E15D2F714E6E",
    "CommonTemplates": "B94237E7-57AC-4347-9151-B08C6C32D1F7",
    "Desktop": "B4BFCC3A-DB2C-424C-B029-7FE99A87C641",
    "Documents": "FDD39AD0-238F-46AF-ADB4-6C85480369C7",
    "Favorites": "1777F761-68AD-4D8A-87BD-30B759FA33DD",
    "Fonts": "FD228CB7-AE11-4AE3-864C-16F3910AB8FE",
    "LocalAppData": "F1B32785-6FBA-4FCF-9D55-7B8E7F157091",
    "NetHood": "C5ABBF53-E17F-4121-8900-86626FC2C973",
    "Pictures": "33E28130-4E1E-4676-835A-98395C3BC3BB",
    "PrintHood": "9274BD8D-CFD1-41C3-B35E-B13F55A758F4",
    "ProgramData": "62AB5D82-FDC1-4DC3-A9DD-070D1D495D97",
    "ProgramFiles": "905E63B6-C1BF-494E-B29C-65B732D3D21A",
    "ProgramFilesCommon": "F7F1ED05-9F6D-47A2-AAAE-29D317C6F066",
    "ProgramFilesCommonX64": "6365D5A7-0F0D-45E5-87F6-0DA56B6A4F7D",
    "ProgramFilesCommonX86": "DE974D24-D9C6-4D3E-BF91-F4455120B917",
    "ProgramFilesX64": "6D809377-6AF0-444B-8957-A3773F02200E",
    "ProgramFilesX86": "7C5A40EF-A0FB-4BFC-874A-C0F2E0B9FA8E",
    "Programs": "A77F5D77-2E2B-44C3-A6A2-ABA601054A51",
    "PublicDesktop": "C4AA340D-F20F-4863-AFEF-F87EF2E6BA25",
    "Recent": "AE50C081-EBD2-438A-8655-8A092E34987A",
    "RoamingAppData": "3EB685DB-65F9-4CF6-A03A-E3EF65729F3D",
    "SendTo": "8983036C-27C0-404B-8F08-102D10DCFD74",
    "StartMenu": "625B53C3-AB48-4EC1-BA1F-A1EF4146FC19",
    "Startup": "B97D20BB-F46A-4C97-BA10-5E3608430854",
    "System": "1AC14E77-02E7-4E5D-B744-2EB1AE5198B7",
    "SystemX86": "D65231B0-B2F1-4857-A4CE-A8E7C6EA7D27",
    "Templates": "A63293E8-664E-48DB-A079-DF759E0509F7",
    "UserProgramFiles": "5CD7AEE2-2219-4A67-B85D-6C9CE15660CB",
    "UserProgramFilesCommon": "BCBD3057-CA5C-4622-B42D-BC56DB0AE516",
    "Windows": "F38BF404-1D43-42F2-9305-67DE0B28FC23",
}
KF_FLAG_DONT_VERIFY = 0x00004000

shell32 = ctypes.WinDLL("shell32")
ole32 = ctypes.WinDLL("ole32")
shell32.SHGetKnownFolderPath.argtypes = [ctypes.c_char_p, wintypes.DWORD, wintypes.HANDLE, ctypes.POINTER(ctypes.c_wchar_p)]
shell32.SHGetKnownFolderPath.restype = ctypes.c_long
ole32.CoTaskMemFree.argtypes = [ctypes.c_void_p]


def known_folder(guid):
    path = ctypes.c_wchar_p()
    hr = shell32.SHGetKnownFolderPath(uuid.UUID(guid).bytes_le, KF_FLAG_DONT_VERIFY, None, ctypes.byref(path))
    if hr != 0:
        sys.exit(f"SHGetKnownFolderPath({guid}) failed: 0x{hr & 0xFFFFFFFF:08x}")
    value = path.value
    ole32.CoTaskMemFree(path)
    return value


def main():
    if ctypes.sizeof(ctypes.c_void_p) != 8:
        sys.exit("gen-known-folders.py: run it with a 64-bit Python (the profiles are 64-bit Windows)")
    profile = os.environ["USERPROFILE"]
    lines = ["name\tpath"]
    for name in sorted(FOLDERS):
        path = known_folder(FOLDERS[name])
        if path.lower().startswith(profile.lower() + "\\") or path.lower() == profile.lower():
            path = "C:\\Users\\User" + path[len(profile):]
        lines.append(f"{name}\t{path}")
    with open(sys.argv[1], "w", encoding="utf-8", newline="\n") as f:
        f.write("\n".join(lines) + "\n")


if __name__ == "__main__":
    main()
