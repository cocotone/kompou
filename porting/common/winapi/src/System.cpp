// Win32 compatibility layer: the system msi/Inspect.cpp resolves the package for, from the profile of the target
// environment (kompou_target.h): the version of Windows (RtlGetVersion,
// through GetModuleHandleW and GetProcAddress as Inspect.cpp finds it), the architecture, the computer and user
// names, the languages and the known folders. Only what Inspect.cpp asks; anything else fails.
//
// - The profiles are 64-bit Windows 11 24H2 (10.0.26100, a workstation) in English (United States, 0x0409), x64 or
//   ARM64. The porting build compiles Inspect.cpp as a 64-bit Windows program (_WIN64; Porting.cmake), so it asks
//   for the 64-bit folders directly.
// - The computer name is the profile's name in capitals (WIN11-X64): it shows in the report (ComputerName) which
//   environment the package was resolved for. The user is "User".
// - The known folders come from porting/common/data/known-folders.tsv (made on Windows by
//   porting/common/tools/gen-known-folders.py), the same for both profiles.
#include "Internal.h"

#include <kompou_target.h>
#include <shlobj.h>
#include <windows.h>

#include <cstdint>
#include <cstdlib>
#include <cstring>
#include <cwchar>
#include <string_view>

extern "C" {
struct winapi_known_folder_row {
    const char* name;
    const wchar_t* path;
};
extern const winapi_known_folder_row winapi_known_folder_rows[];
extern const size_t winapi_known_folder_row_count;
}

namespace {

struct Profile {
    const char* name;
    const wchar_t* computerName;
    WORD architecture;
};
constexpr Profile kProfiles[] = {
    {"win11-x64", L"WIN11-X64", PROCESSOR_ARCHITECTURE_AMD64},
    {"win11-arm64", L"WIN11-ARM64", PROCESSOR_ARCHITECTURE_ARM64},
};
constexpr const char* kProfileNames[] = {"win11-x64", "win11-arm64"};
const Profile* g_profile = &kProfiles[0];

constexpr DWORD kMajor = 10, kMinor = 0, kBuild = 26100;
constexpr LANGID kLanguage = 0x0409;
constexpr const wchar_t* kUser = L"User";

// The modules GetModuleHandleW knows: ntdll.dll for RtlGetVersion.
int g_ntdll;
int g_kernel32;

LONG WINAPI rtlGetVersion(OSVERSIONINFOEXW* info) {
    if (!info) return static_cast<LONG>(0xC000000DL);  // STATUS_INVALID_PARAMETER
    DWORD size = info->dwOSVersionInfoSize;
    if (size != sizeof(OSVERSIONINFOEXW)) return static_cast<LONG>(0xC000000DL);
    *info = {};
    info->dwOSVersionInfoSize = size;
    info->dwMajorVersion = kMajor;
    info->dwMinorVersion = kMinor;
    info->dwBuildNumber = kBuild;
    info->dwPlatformId = 2;  // VER_PLATFORM_WIN32_NT
    info->wProductType = VER_NT_WORKSTATION;
    return 0;
}

/// Module names compare without case, as on Windows (ASCII names only here).
bool sameName(LPCWSTR a, const wchar_t* b) {
    auto lower = [](wchar_t c) { return c >= L'A' && c <= L'Z' ? wchar_t(c - L'A' + L'a') : c; };
    for (; *a && *b; ++a, ++b)
        if (lower(*a) != lower(*b)) return false;
    return *a == *b;
}

/// The FOLDERID_ names of <knownfolders.h>, for the rows of known-folders.tsv.
struct FolderName {
    const GUID* id;
    const char* name;
};
#define WINAPI_FOLDER(n) {&FOLDERID_##n, #n}
constexpr FolderName kFolderNames[] = {
    WINAPI_FOLDER(AdminTools), WINAPI_FOLDER(CommonAdminTools), WINAPI_FOLDER(CommonPrograms),
    WINAPI_FOLDER(CommonStartMenu), WINAPI_FOLDER(CommonStartup), WINAPI_FOLDER(CommonTemplates),
    WINAPI_FOLDER(Desktop), WINAPI_FOLDER(Documents), WINAPI_FOLDER(Favorites), WINAPI_FOLDER(Fonts),
    WINAPI_FOLDER(LocalAppData), WINAPI_FOLDER(NetHood), WINAPI_FOLDER(Pictures), WINAPI_FOLDER(PrintHood),
    WINAPI_FOLDER(ProgramData), WINAPI_FOLDER(ProgramFiles), WINAPI_FOLDER(ProgramFilesX64),
    WINAPI_FOLDER(ProgramFilesX86), WINAPI_FOLDER(ProgramFilesCommon), WINAPI_FOLDER(ProgramFilesCommonX64),
    WINAPI_FOLDER(ProgramFilesCommonX86), WINAPI_FOLDER(Programs), WINAPI_FOLDER(PublicDesktop),
    WINAPI_FOLDER(Recent), WINAPI_FOLDER(RoamingAppData), WINAPI_FOLDER(SendTo), WINAPI_FOLDER(StartMenu),
    WINAPI_FOLDER(Startup), WINAPI_FOLDER(System), WINAPI_FOLDER(SystemX86), WINAPI_FOLDER(Templates),
    WINAPI_FOLDER(UserProgramFiles), WINAPI_FOLDER(UserProgramFilesCommon), WINAPI_FOLDER(Windows),
};
#undef WINAPI_FOLDER

const wchar_t* knownFolder(REFKNOWNFOLDERID id) {
    for (auto& f : kFolderNames) {
        if (!IsEqualGUID(*f.id, id)) continue;
        for (size_t i = 0; i < winapi_known_folder_row_count; ++i)
            if (std::strcmp(winapi_known_folder_rows[i].name, f.name) == 0) return winapi_known_folder_rows[i].path;
        return nullptr;
    }
    return nullptr;
}

} // namespace

extern "C" {

bool winapi_set_target_profile(const char* name) {
    for (auto& p : kProfiles)
        if (name && std::strcmp(p.name, name) == 0) {
            g_profile = &p;
            return true;
        }
    return false;
}

const char* winapi_target_profile(void) { return g_profile->name; }

const char* const* winapi_target_profiles(size_t* count) {
    if (count) *count = sizeof kProfileNames / sizeof kProfileNames[0];
    return kProfileNames;
}

// --- modules: only for RtlGetVersion (Inspect.cpp) ------------------------------------------------------------------

HMODULE WINAPI GetModuleHandleW(LPCWSTR moduleName) {
    if (moduleName && sameName(moduleName, L"ntdll.dll")) return reinterpret_cast<HMODULE>(&g_ntdll);
    if (moduleName && sameName(moduleName, L"kernel32.dll")) return reinterpret_cast<HMODULE>(&g_kernel32);
    SetLastError(ERROR_MOD_NOT_FOUND);
    return nullptr;
}

FARPROC WINAPI GetProcAddress(HMODULE module, LPCSTR procName) {
    // An ordinal (a value below 0x10000 in place of the name) is not a name the layer has.
    if (module == reinterpret_cast<HMODULE>(&g_ntdll) && reinterpret_cast<uintptr_t>(procName) > 0xFFFF &&
        std::strcmp(procName, "RtlGetVersion") == 0)
        return reinterpret_cast<FARPROC>(reinterpret_cast<void*>(&rtlGetVersion));
    SetLastError(ERROR_PROC_NOT_FOUND);
    return nullptr;
}

// --- the system ------------------------------------------------------------------------------------------------------

void WINAPI GetNativeSystemInfo(LPSYSTEM_INFO info) {
    if (!info) return;
    *info = {};
    info->wProcessorArchitecture = g_profile->architecture;
}

BOOL WINAPI GetComputerNameW(LPWSTR buffer, LPDWORD size) {
    if (!size) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD length = DWORD(std::wcslen(g_profile->computerName));
    if (!buffer || *size < length + 1) {
        *size = length + 1;
        SetLastError(ERROR_BUFFER_OVERFLOW);
        return FALSE;
    }
    std::wmemcpy(buffer, g_profile->computerName, length + 1);
    *size = length;  // without the terminating null
    return TRUE;
}

BOOL WINAPI GetUserNameW(LPWSTR buffer, LPDWORD size) {
    if (!size) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return FALSE;
    }
    DWORD length = DWORD(std::wcslen(kUser));
    if (!buffer || *size < length + 1) {
        *size = length + 1;
        SetLastError(ERROR_INSUFFICIENT_BUFFER);
        return FALSE;
    }
    std::wmemcpy(buffer, kUser, length + 1);
    *size = length + 1;  // with the terminating null
    return TRUE;
}

LANGID WINAPI GetUserDefaultLangID(void) { return kLanguage; }
LANGID WINAPI GetSystemDefaultLangID(void) { return kLanguage; }

HRESULT WINAPI SHGetKnownFolderPath(REFKNOWNFOLDERID id, DWORD flags, HANDLE token, PWSTR* path) {
    if (!path) return E_INVALIDARG;
    *path = nullptr;
    // KF_FLAG_DONT_VERIFY (and none) only: the profile's folders exist nowhere to verify or create.
    if ((flags & ~DWORD(KF_FLAG_DONT_VERIFY)) != 0 || token) return E_INVALIDARG;
    const wchar_t* folder = knownFolder(id);
    if (!folder) return HRESULT_FROM_WIN32(ERROR_FILE_NOT_FOUND);
    size_t n = std::wcslen(folder) + 1;
    auto* copy = static_cast<PWSTR>(std::malloc(n * sizeof(wchar_t)));  // CoTaskMemFree frees it (Kernel32.cpp)
    if (!copy) return E_OUTOFMEMORY;
    std::wmemcpy(copy, folder, n);
    *path = copy;
    return S_OK;
}

} // extern "C"
