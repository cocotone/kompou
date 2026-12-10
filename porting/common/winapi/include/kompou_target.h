// Win32 compatibility layer: the profile of the target environment. Not a
// Windows header: kompou's entry point (porting/common/src/cli/PosixMain.cpp) selects the profile with `--target`.
//
// macOS and Linux have no "this PC" for `kompou inspect` to resolve the folders and properties of Windows Installer
// for. The layer answers the system questions of msi/Inspect.cpp (the version and the architecture of Windows, the
// known folders, the computer and user names, the languages) from a profile instead: win11-x64 (the default) or
// win11-arm64.
#pragma once

#include <cstddef>

extern "C" {

/// Selects the profile named `name`. Returns false (and changes nothing) for an unknown name.
bool winapi_set_target_profile(const char* name);
/// The name of the selected profile.
const char* winapi_target_profile(void);
/// The names of the profiles, the default first.
const char* const* winapi_target_profiles(size_t* count);

}
