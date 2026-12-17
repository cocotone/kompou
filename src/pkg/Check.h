// What a macOS package (`--target pkg`, `--target dmg`) can install, checked before anything is
// written: the `macos` section, where each directory goes on macOS, and the declarations that only
// Windows Installer knows (registry values, services, custom actions, ...).
//
// A declaration that has no meaning on macOS is an error, never left out silently: the definition
// says per target what to install (`target()`, docs/macos.md). The settings of the .msi that install
// nothing (arp, media, properties, the dialog set, the product code page) are ignored; of majorUpgrade, pkg::lower takes
// whether an older package may replace a newer one.
//
// Codes: KOMPOU1700-1799 (docs/diagnostics.md); the rules shared with the .msi keep their codes
// (KOMPOU1013 a missing parent directory, KOMPOU1043 a missing source file, ...).
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <map>
#include <string>

namespace kompou::pkg {

struct Layout {
    /// Directory id (yours, or a macOS folder) -> absolute path in the system domain, with
    /// macos.pkg.installLocations applied.
    std::map<std::string, std::string> paths;
    size_t components = 0;
    size_t files = 0;
};

/// Checks `pkg` for a macOS target ("pkg" or "dmg", named in the messages). Returns false when there
/// are errors.
bool check(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d);

/// True when the build writes an uninstaller next to the package (macos.pkg.uninstaller, on by default): `--target pkg`
/// for the whole computer or for one user. Not yet in a disk image, nor for a package that can be installed for either.
bool makesUninstaller(const ir::Package& pkg, const std::string& target);

/// True for "com.example.app": two or more parts of letters, digits and "-", separated by ".".
bool isReverseDnsIdentifier(const std::string& id);

} // namespace kompou::pkg
