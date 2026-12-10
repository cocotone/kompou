// Win32 compatibility layer: <shlobj.h> (SHGetKnownFolderPath for msi/Inspect.cpp; Phase 5).
#pragma once

#include "knownfolders.h"
#include "objbase.h"

#define KF_FLAG_DEFAULT 0x00000000u
#define KF_FLAG_DONT_VERIFY 0x00004000u

extern "C" {
HRESULT WINAPI SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR* path);
}
