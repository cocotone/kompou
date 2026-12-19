// The disk image of `--target dmg`: a volume with the installer package and its uninstaller, the Finder window that shows them
// (dmg/DsStore.h) and its background picture, as an HFS+ volume (dmg/Hfs.h) in a compressed UDIF image
// (dmg/Udif.h).
//
//   <volume name>/
//     <product>.pkg        the installer package (signed when the build signs)
//     Uninstall <product>.pkg
//                          the uninstaller (pkg/Uninstaller.h), signed like it, unless there is none
//     .background/<file>   the picture of the window (hidden), when macos.dmg.background is given
//     .DS_Store            the window: its size, the icon view, the picture and where the icons of the packages are
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <string>

namespace kompou::dmg {

struct DiskImage {
    std::string volumeName;
    std::string packagePath;  // the .pkg on the build machine
    std::string packageName;  // its name on the volume: "Example Synth.pkg"
    std::string uninstallerPath;  // the uninstaller on the build machine, or ""
    std::string uninstallerName;  // its name on the volume: "Uninstall Example Synth.pkg"
    std::string background;   // the picture (absolute path), or ""
    int windowWidth = 0, windowHeight = 0;  // points; 0: the size of a PNG picture, else 640 x 400
    int iconSize = 0;                        // points; 0: 128
    int64_t time = 0;                        // seconds since 1970: every date of the volume
};

/// The name of a file for a product name: '/' and ':' (the separators of macOS) become '-'.
std::string fileNameFor(const std::string& productName);

/// Writes the disk image to `outPath`, with the raw volume in `workDir`. Reports KOMPOU4106 for a name the
/// volume cannot hold and KOMPOU4105 when a file cannot be read or written.
bool build(const DiskImage& image, const std::string& outPath, const std::string& workDir, Diagnostics& d);

} // namespace kompou::dmg
