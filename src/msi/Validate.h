// ICE validation (Windows Installer "Internal Consistency Evaluators").
//
// Works like the SDK's MsiVal2: the .cub file (normally darice.cub) is merged
// into a temporary copy of the package and its _ICESequence is executed with
// MsiSequence. ICE custom actions report through INSTALLMESSAGE_USER records of
// the form "ICExx<TAB>type<TAB>description<TAB>help<TAB>table<TAB>column<TAB>keys...".
#pragma once

#include "core/Diagnostics.h"

#include <string>
#include <vector>

namespace kompou::msi {

struct IceMessage {
    std::string ice;          // "ICE03"
    int type = 0;             // 0 failure, 1 error, 2 warning, 3 info
    std::string description;
    std::string helpUrl;
    std::string table;
    std::string column;
    std::vector<std::string> keys;
};

/// Runs ICE validation. Throws FatalError if the package or cub cannot be opened.
std::vector<IceMessage> runIceValidation(const std::string& msiPath, const std::string& cubPath);

/// Finds darice.cub: explicit path, %KOMPOU_CUB%, a cached copy, or extracts it from
/// the Windows SDK's MsiVal2 installer (Windows Kits\10\bin\<ver>\x86\MsiVal2*.msi).
/// Returns an empty string (and adds a diagnostic) when none is available.
std::string locateDariceCub(const std::string& explicitPath, Diagnostics& diags);

/// Converts ICE messages to diagnostics with an explanation and a fix (see IceHints.cpp).
/// Warnings listed in `acceptedWarnings` ("ICE61", ...) are reported as info.
void iceToDiagnostics(const std::vector<IceMessage>& msgs, Diagnostics& diags);

/// Human/AI oriented explanation of an ICE (cause + fix). Empty if unknown.
std::string iceHint(const std::string& ice);

} // namespace kompou::msi
