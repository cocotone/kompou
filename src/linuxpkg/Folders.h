// The folders of Linux that a Linux package (`--target deb`, `--target rpm`) installs into: the LinuxFolder ids of types/msi.d.ts. They
// play the part that the standard folders of Windows Installer play for a .msi and pkg/Folders.h for a .pkg.
//
// A package is for the whole computer. The paths are those of the merged /usr that every supported distribution has.
#pragma once

#include "ir/Model.h"

#include <string>
#include <vector>

namespace kompou::linuxpkg {

struct LinuxFolder {
    const char* id;
    const char* path;  // absolute, without a trailing "/"; folderPath() gives that of a package
};

/// Every folder, in the order of types/msi.d.ts.
const std::vector<LinuxFolder>& linuxFolders();

/// The folder with this id, or null.
const LinuxFolder* findLinuxFolder(const std::string& id);

/// Where the folder is in a package of `target` ("deb" or "rpm") for `platform`: its path, but
///   - the libraries of a .deb are in a folder for the processor (/usr/lib/x86_64-linux-gnu, Debian's multiarch), and 32-bit ones of an
///     .rpm in /usr/lib;
///   - the LV2 plug-ins of 64-bit programs are in /usr/lib64/lv2 on the systems of rpm, whose hosts do not look into /usr/lib/lv2.
std::string folderPath(const LinuxFolder& folder, const std::string& target, ir::Platform platform);

/// Whether `path` is a folder that other packages of `target` have too, with owners and modes that can differ between the systems (/usr/bin is 0555
/// in Fedora). An .rpm does not list it, and linux.modes cannot change it.
bool isSystemFolder(const std::string& path, const std::string& target);

/// Where the unit files of systemd's system manager are: those of a package are enabled and started (linuxpkg/Scripts.h).
constexpr const char* kSystemUnitFolder = "/usr/lib/systemd/system";

} // namespace kompou::linuxpkg
