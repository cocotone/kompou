// Replacement of src/msi/Validate.cpp for macOS / Linux.
//
// ICE validation runs the custom actions of darice.cub in the Windows Installer engine (MsiDatabaseMerge,
// MsiOpenPackage, MsiSequence), which macOS and Linux do not have. `kompou validate` and `kompou build --validate` stop
// with KOMPOU5003 instead of skipping the check: skipping it silently would let a CI job believe the package was
// validated. The checks before writing (_Validation: NOT NULL, types, widths) and lint run on every OS.
// iceToDiagnostics is the root's, unchanged; iceHint is in the root's IceHints.cpp.
#include "msi/Validate.h"

#include "core/Text.h"

namespace kompou::msi {

namespace {

constexpr const char* kNoEngine = "ICE validation needs Windows Installer (msi.dll), which macOS and Linux do not have";
constexpr const char* kFix =
    "Build without --validate here, and run `kompou validate <package>.msi` on Windows\n"
    "(for example a Windows job of the same CI workflow that takes the package as an artifact).";

} // namespace

std::vector<IceMessage> runIceValidation(const std::string& msiPath, const std::string& cubPath) {
    throw FatalError("KOMPOU5003", kNoEngine, kFix);
}

std::string locateDariceCub(const std::string& explicitPath, Diagnostics& diags) {
    // Before looking for the cub: without the engine it would not be used.
    diags.error("KOMPOU5003", explicitPath.empty() ? "validate" : "--cub", kNoEngine, kFix);
    return {};
}

void iceToDiagnostics(const std::vector<IceMessage>& msgs, Diagnostics& diags) {
    for (auto& m : msgs) {
        if (m.type == 3) continue;  // informational
        Diagnostic d;
        d.severity = m.type == 2 ? Severity::Warning : Severity::Error;
        d.code = m.ice;
        if (!m.table.empty()) {
            d.where = "table " + m.table;
            if (!m.column.empty()) d.where += "." + m.column;
            if (!m.keys.empty()) d.where += " [" + join(m.keys, "/") + "]";
        }
        d.message = m.description;
        d.fix = iceHint(m.ice);
        if (d.fix.empty())
            d.fix = "See the Windows Installer reference for " + m.ice + (m.helpUrl.empty() ? "" : " (" + m.helpUrl + ")") + ".";
        diags.add(std::move(d));
    }
}

} // namespace kompou::msi
