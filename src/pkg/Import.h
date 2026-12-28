// `kompou import` of a macOS package (.pkg) or disk image (.dmg): the definition (installer.ts) and
// the files it installs, so that the package can be built again, or a product can be kept from its released packages.
//
// One that Kompou built is read back the way pkg::lower wrote it: the choices of the Distribution become the features, the
// component packages their files, the scripts packages macos.pkg.preinstall and postinstall, the pages in Resources/ the
// pages of the installer, the packages of earlier features macos.pkg.previousFeatures, identifiers that are not the
// default ones macos.pkg.packageIdentifiers, and the uninstaller next to the package (or on the disk
// image) macos.pkg.uninstaller. A disk image gives macos.dmg as well.
//
// What a package does not hold is made up and listed in the notes: product.manufacturer and product.upgradeCode, and
// the components, one per folder of a feature (a .pkg has no components; they do not change it). Built again with the
// time of the original (SOURCE_DATE_EPOCH, ImportReport::time), the definition gives the same bytes; the ctest
// import.pkg-* and import.dmg-* check that.
//
// The texts of a package in several languages go into strings/<culture>.json (loc()), and the pages that differ into
// macos/<language>/. A .pkg has the languages without a region: the cultures are the usual ones (pkg/LanguagesReader.h).
//
// A package of another tool (pkgbuild, productbuild, ...) gives a definition that installs the same files under the same package
// identifiers. What it says of features, versions and checks is read by pkg/OtherTools.h; its scripts are written to
// macos/scripts/, and the definition does not run them. Where a package of Kompou would be damaged, items that a definition
// cannot have are left out with a warning; what leads out of the output folder is refused in both.
//
// The package can be of anyone, whatever it says about Kompou. The whole package is read and checked before the first file is
// written: names that lead out of the output folder, links that lead out of the package, and files that are far larger than
// the package are refused. Links are made last, so no file is written through one.
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kompou::pkg {

struct ImportOptions {
    std::string packagePath;      // a .pkg or a .dmg
    std::string outPath;          // the installer.ts to write; the files go into folders next to it
    bool force = false;           // overwrite an existing installer.ts
    std::string uninstallerPath;  // the uninstaller of a .pkg; "" = "Uninstall <name>.pkg" next to it
    /// What the files may take on the disk, as for a .msi (msi::ImportOptions): this many bytes, and `maxGrowth` times the
    /// size of the package.
    uint64_t maxFiles = uint64_t(1) << 30;
    uint64_t maxGrowth = 200;
};

struct ImportReport {
    bool diskImage = false;
    size_t directories = 0, features = 0, components = 0, files = 0;
    std::string uninstaller;  // where the uninstaller was read from; "" when there was none
    std::string otherTool;    // what built the package, when it was not Kompou: "InstallCmds-883 (26C91)"
    int64_t time = 0;         // the creation time of the package: SOURCE_DATE_EPOCH for a build with the same bytes
    std::vector<std::string> notes;  // what the definition does not carry over exactly (one line each)
};

/// Writes opt.outPath and the folders next to it. Returns false with diagnostics on errors.
bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags);

} // namespace kompou::pkg
