// Win32 compatibility layer: <msi.h>. The Windows Installer functions the root uses outside the database API
// (msiquery.h): the handles and the file hash (winapi/src/Crypto.cpp).
//
// The backend implements the database API. There is no Windows
// Installer engine on macOS / Linux: the porting's msi/Validate.cpp, the only user of the engine, stops with a
// diagnostic.
#pragma once

#include "windows.h"
#include "wtypes.h"

typedef ULONG MSIHANDLE;  // 32 bits, as on Windows

typedef struct _MSIFILEHASHINFO {
    ULONG dwFileHashInfoSize;
    ULONG dwData[4];
} MSIFILEHASHINFO, *PMSIFILEHASHINFO;

extern "C" {
UINT WINAPI MsiCloseHandle(MSIHANDLE handle);
UINT WINAPI MsiGetFileHashW(LPCWSTR filePath, DWORD options, PMSIFILEHASHINFO hash);
}
