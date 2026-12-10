// `kompou inspect`: what a package does to a system, read from its tables without installing it.
//
// The report resolves directories to the paths they get on this PC (for the per-machine or the
// per-user installation), decodes the rows that change the system (files, folders, registry,
// shortcuts, environment variables, services, file associations, COM classes, INI files), the
// custom actions and the sequences they run in (first installation and uninstallation), the
// launch conditions, searches, upgrade rules, the Programs and Features entry, and what is left
// behind after uninstallation. It works on any .msi, not only on packages built by Kompou.
//
// The result is a JSON document (format "kompou-inspect/1"); docs/gui.md describes its fields.
// It is read by `kompou inspect` and by the Previewer of kompou-gui.
#pragma once

#include "msi/Dump.h"

#include <map>
#include <set>
#include <string>

namespace kompou::msi {

struct InspectOptions {
    /// "machine", "user", or empty for the package's own default (ALLUSERS / MSIINSTALLPERUSER).
    std::string scope;
    /// Property overrides, like `msiexec PROPERTY=value` (e.g. INSTALLFOLDER=D:\Apps\Example\).
    std::map<std::string, std::string> properties;
};

/// Builds the report for a snapshot (see readSnapshot). `packagePath` is only reported.
/// `binaries` holds the Binary table rows that contain scripts (see scriptBinaryNames), so the
/// report can show the code of script custom actions.
std::string inspectJson(const Snapshot& snapshot, const std::string& packagePath, const InspectOptions& opt = {},
                        const std::map<std::string, std::string>& binaries = {});

/// The Binary rows that hold custom action scripts (Kompou JavaScript, JScript, VBScript).
std::set<std::string> scriptBinaryNames(const Snapshot& snapshot);

/// Reads the package and builds the report. Throws FatalError when the package cannot be read.
std::string inspectPackageJson(const std::string& msiPath, const InspectOptions& opt = {});

} // namespace kompou::msi
