// The folders of macOS that a macOS package (`--target pkg`, `--target dmg`) installs into: the
// MacFolder ids of types/msi.d.ts. They play the part that the standard folders of Windows
// Installer (ProgramFiles64Folder, ...) play for a .msi.
//
// The paths are those of the system domain (the whole computer). A per-user package installs into the
// user's home domain, where the installer puts the same paths below the home folder: /Library becomes
// ~/Library. A few folders have no meaning there (LaunchDaemons, /usr/local/bin): `systemOnly`.
#pragma once

#include <string>
#include <vector>

namespace kompou::pkg {

struct MacFolder {
    const char* id;
    const char* path;         // absolute, without a trailing "/"
    bool systemOnly = false;  // only in a per-machine package
};

/// Every macOS folder, in the order of types/msi.d.ts.
const std::vector<MacFolder>& macFolders();

/// The folder with this id, or null.
const MacFolder* findMacFolder(const std::string& id);

} // namespace kompou::pkg
