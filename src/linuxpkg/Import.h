// `kompou import` of a Linux package (.deb, .rpm): the definition (installer.ts) and the files it installs, so that the package can be
// built again, or a product can be kept from its released packages.
//
// A package of Kompou is read back the way linuxpkg::lower and the writers made it: the control file of the .deb or the header of the
// .rpm becomes the `linux` section, the scripts of the definition are taken out of those that Kompou wrote around them, and
// the files go below files/ with their installed paths. Built again with the time of the original (SOURCE_DATE_EPOCH,
// ImportReport::time), the definition gives the same bytes; the ctest import.deb-* and import.rpm-* check that.
//
// To tell a package of Kompou, there is no mark in it that could be wrong: what was read is written again in memory, the control
// archive or the header and the order, modes and times of the files, and has to be the same.
//
// Any other package is one of another tool (dpkg-deb, rpmbuild, or a Kompou that writes it in another way). Its definition installs the
// same files under the same package name, but a rebuild has other bytes. What a definition cannot say is left out, with a warning or a
// note that names it: scripts, which are put into linux/scripts/ (KOMPOU8011), files outside the folders of a definition
// (KOMPOU8012), a name or version that it cannot have (KOMPOU8014), relations (KOMPOU8015), owners and capabilities (KOMPOU8016).
//
// What a package does not hold is made up and listed in the notes: product.upgradeCode and, for a .deb, product.manufacturer; the name
// of the product, which is that of the package; and the components, one per folder.
//
// The package can be of anyone. All of it is read and checked before the first file is written (core/OutputFolder.h): paths that
// lead out of the output folder, and files that are far larger than the package, are refused.
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

struct ImportOptions {
    std::string packagePath;  // a .deb or an .rpm
    std::string outPath;      // the installer.ts to write; the files go into folders next to it
    bool force = false;       // overwrite an existing installer.ts
    /// What the files may take on the disk, as for the other packages (msi::ImportOptions): this many bytes, and `maxGrowth` times the
    /// size of the package.
    uint64_t maxFiles = uint64_t(1) << 30;
    uint64_t maxGrowth = 200;
};

struct ImportReport {
    bool rpm = false;
    size_t directories = 0, components = 0, files = 0, links = 0;
    std::string otherTool;           // why the package is none that this Kompou builds; "" when it is
    int64_t time = 0;                // the time in the package: SOURCE_DATE_EPOCH for a build with the same bytes
    std::vector<std::string> notes;  // what the definition does not carry over exactly (one line each)
};

/// Writes opt.outPath and the folders next to it. Returns false with diagnostics on errors.
bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags);

} // namespace kompou::linuxpkg
