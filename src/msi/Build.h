// MSI back end entry point: IR -> tables -> cabinet -> .msi
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "msi/Tables.h"

#include <functional>
#include <string>
#include <vector>

namespace kompou::msi {

struct BuildOptions {
    std::string outputPath;
    std::string caHostDll;     // CA host DLL (x64/x86 matching the package)
    std::string dumpTablesPath; // write the --dump-tables JSON here (empty = no dump)
    bool keepWorkDir = false;
    /// Receives the files written next to the .msi (external cabinets, uncompressed layout).
    std::vector<std::string>* extraOutputs = nullptr;
    /// Called with the external cabinets (built in the work folder) before they are placed next to the
    /// package and before the database is written: code signing signs them here and adds the
    /// MsiDigitalSignature rows (sign/Package.h). Returning false stops the build.
    std::function<bool(const std::vector<std::string>& cabinets, Database& db)> beforeWrite;
};

/// Returns true on success. Diagnostics carry errors and warnings.
bool buildMsi(const ir::Package& pkg, const BuildOptions& opt, Diagnostics& diags);

} // namespace kompou::msi
