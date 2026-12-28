// Front end: turns installer.ts (or .js / .json) into definition JSON.
//
//   installer.ts --esbuild (bundle, strip types, CommonJS, "kompou" external)-->
//   JavaScript --QuickJS (via choc) with the embedded kompou runtime--> JSON
//
// Custom action scripts are bundled the same way and stored in the IR.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <string>

namespace kompou::frontend {

struct Options {
    std::string entry;        // installer.ts / installer.js / definition.json
    std::string esbuildPath;  // explicit esbuild executable (optional)
    std::string target = "msi";  // what the build writes, as target() returns it: msi | pkg | dmg | deb | rpm
};

/// Evaluates the entry and returns the definition as JSON text.
bool evaluateDefinition(const Options& opt, std::string& json, Diagnostics& diags);

/// Bundles every script custom action of `pkg` (fills ScriptCustomAction::bundledCode).
bool bundleCustomActions(ir::Package& pkg, const Options& opt, Diagnostics& diags);

/// Locates esbuild: explicit path, %KOMPOU_ESBUILD%, node_modules next to the entry
/// (or a parent, up to the project's folder: projectFolders in core/Paths.h), esbuild.exe in
/// the executable's folder, node_modules next to the executable (or a parent, by the same
/// rule), then PATH. Empty if not found.
std::string findEsbuild(const std::string& explicitPath, const std::string& entryDir);

} // namespace kompou::frontend
