// `kompou import` of a macOS package (.pkg) or disk image (.dmg) that Kompou built: the definition (installer.ts) and
// the files it installs, so that the package can be built again, or a product can be kept from its released packages.
//
// The package is read back the way pkg::lower wrote it: the choices of the Distribution become the features, the
// component packages their files, the scripts packages macos.pkg.preinstall and postinstall, the pages in Resources/ the
// pages of the installer, the packages of earlier features macos.pkg.previousFeatures, and the uninstaller next to the
// package (or on the disk image) macos.pkg.uninstaller. A disk image gives macos.dmg as well.
//
// What a package does not hold is made up and listed in the notes: product.manufacturer and product.upgradeCode, and
// the components, one per folder of a feature (a .pkg has no components; they do not change it). Built again with the
// time of the original (SOURCE_DATE_EPOCH, ImportReport::time), the definition gives the same bytes; the ctest
// import.pkg-* and import.dmg-* check that.
//
// The texts of a package with several languages go into strings/<culture>.json (loc()), and the pages that differ into
// macos/<language>/. A .pkg has the languages without a region: the cultures are the usual ones (pkg::culturesOf).
//
// Packages of other tools (pkgbuild, productbuild, ...) are refused for now (KOMPOU8005).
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
};

struct ImportReport {
    bool diskImage = false;
    size_t directories = 0, features = 0, components = 0, files = 0;
    std::string uninstaller;  // where the uninstaller was read from; "" when there was none
    int64_t time = 0;         // the creation time of the package: SOURCE_DATE_EPOCH for a build with the same bytes
    std::vector<std::string> notes;  // what the definition does not carry over exactly (one line each)
};

/// Whether a file or folder of a package can have this name in the output folder: "." and ".." lead elsewhere, and on
/// Windows so do "\" and "C:", and a "." or space at the end is dropped.
bool isPlainName(const std::string& name, bool windows);

/// Writes opt.outPath and the folders next to it. Returns false with diagnostics on errors.
bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags);

} // namespace kompou::pkg
