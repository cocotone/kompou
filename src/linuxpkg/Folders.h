// The folders of Linux that a Linux package (`--target deb`) installs into: the LinuxFolder ids of types/msi.d.ts. They
// play the part that the standard folders of Windows Installer play for a .msi and pkg/Folders.h for a .pkg.
//
// A package is for the whole computer. The paths are those of the merged /usr that every supported distribution has.
#pragma once

#include <string>
#include <vector>

namespace kompou::linuxpkg {

struct LinuxFolder {
    const char* id;
    const char* path;  // absolute, without a trailing "/"
};

/// Every folder, in the order of types/msi.d.ts.
const std::vector<LinuxFolder>& linuxFolders();

/// The folder with this id, or null.
const LinuxFolder* findLinuxFolder(const std::string& id);

/// Where the unit files of systemd's system manager are: those of a package are enabled and started (linuxpkg/Scripts.h).
constexpr const char* kSystemUnitFolder = "/usr/lib/systemd/system";

} // namespace kompou::linuxpkg
