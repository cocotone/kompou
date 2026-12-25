// `kompou import`: turns an existing .msi back into a definition (installer.ts) plus the files it
// installs, so that a product built with another tool can move to Kompou.
//
// Tables with a declarative form in Kompou (product, directories, features, components with their
// files, registry values, shortcuts, ...) become that form; the identities that matter for
// servicing are kept as they are (ProductCode, UpgradeCode, component GUIDs, every table key). Rows
// Kompou cannot express (and tables it has no form for) go into `tables` unchanged, and actions
// that are not standard actions into `sequences` with their sequence numbers. Rebuilding the
// definition and comparing the result with `kompou diff` shows what is left over.
#pragma once

#include "core/Diagnostics.h"

#include <string>
#include <utility>
#include <vector>

namespace kompou::msi {

struct ImportOptions {
    std::string msiPath;
    std::string outPath;  // installer.ts to write; the files go into folders next to it
    bool force = false;   // overwrite an existing installer.ts
};

struct ImportReport {
    size_t directories = 0, features = 0, components = 0, files = 0;
    std::vector<std::pair<std::string, size_t>> rawTables;  // table -> rows written to `tables`
    size_t sequenceEntries = 0;                              // entries written to `sequences`
    size_t missingFiles = 0;                                 // files that could not be extracted
    /// What the definition does not reproduce exactly (one line each).
    std::vector<std::string> notes;
};

/// Writes opt.outPath and the payload folders next to it. Returns false with diagnostics on errors. The package can be of
/// anyone: nothing is written outside of the folder of opt.outPath, and no file is read outside of the package's folder.
bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags);

} // namespace kompou::msi
