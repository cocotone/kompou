// The whole `kompou build` pipeline as one call, shared by the CLI and kompou-gui:
//
//   installer.ts --frontend--> definition JSON --FromJson--> IR --lint--> MSI back end --> .msi
//   (+ optional code signing, table dump, baseline upgrade check and ICE validation)
//                                                                   \--> macOS back end --> .pkg / .dmg
//
// The target (`--target`) chooses the back end. The definition sees it through `target()`, so that
// one installer.ts can say per target what to install. The macOS back end is experimental: it is
// built only with the CMake option KOMPOU_EXPERIMENTAL_MACOS (kMacosTargets).
//
// Progress messages ("built ...", "signed ...") go to the log callback; problems go to the
// diagnostics. Nothing is printed directly.
#pragma once

#include "core/Diagnostics.h"

#include <functional>
#include <optional>
#include <string>

#ifndef KOMPOU_EXPERIMENTAL_MACOS
#define KOMPOU_EXPERIMENTAL_MACOS 0
#endif

namespace kompou::pipeline {

/// What `kompou build` writes: a Windows Installer package, a macOS installer package, or a macOS disk
/// image that carries the installer package.
enum class Target { Msi, Pkg, Dmg };

/// "msi", "pkg" or "dmg": the value of --target, of target() in a definition, and the file extension.
const char* targetName(Target t);

/// The target named by --target, or nullopt. It knows pkg and dmg in every build, so that a build without
/// them can say why it refuses them.
std::optional<Target> parseTarget(const std::string& name);

/// Whether this kompou writes the macOS targets (pkg, dmg). They are experimental, built only with the
/// CMake option KOMPOU_EXPERIMENTAL_MACOS (docs/macos.md); releases are built without it.
constexpr bool kMacosTargets = KOMPOU_EXPERIMENTAL_MACOS != 0;

/// KOMPOU0005: `what` ("--target pkg", "--stage pkg") needs the macOS targets, which this kompou was
/// built without.
void refuseMacosTargets(const std::string& what, Diagnostics& d);

struct BuildRequest {
    Target target = Target::Msi;
    std::string entry;          // installer.ts / .js / .json (absolute or relative to the current folder)
    std::string outputPath;     // empty = <entry name>.<msi|pkg|dmg> next to the entry
    std::string culture;        // "de-DE"; empty = from product.language, else en-US
    std::string stringsDir;     // strings files; empty = strings/ next to the entry
    // "{culture}" in outputPath, dumpTablesPath, dumpIrPath and baselinePath is replaced by the
    // culture of the build.
    std::string esbuildPath;    // empty = search (see frontend::findEsbuild)
    std::string caHostDll;      // empty = the CA host embedded in the running executable
    std::string dumpTablesPath; // empty = no table dump
    std::string dumpIrPath;     // empty = no IR dump
    std::string baselinePath;   // empty = no upgrade check
    // Code signing (src/sign, docs/signing.md).
    std::string signingConfig;  // signing.json: sign the payload, the cabinets and the package (empty = no signing)
    std::string stagingDir;     // where the payload is copied and signed (empty = a folder of the work folder)
    std::string payloadDir;     // build from this staging folder, signed by `kompou sign --stage payload`
    bool stageOnly = false;     // `kompou stage`: copy the payload into stagingDir and stop
    bool dryRun = false;        // print the signing plan and stop
    bool validate = false;      // run ICE validation
    std::string cubPath;        // empty = darice.cub from the Windows SDK
};

struct BuildResult {
    bool built = false;         // the .msi was written (diagnostics may still contain errors from validation)
    std::string outputPath;
    std::string culture;        // the culture that was built ("en-US")
    size_t components = 0;
    size_t files = 0;
};

using Log = std::function<void(const std::string&)>;

/// Runs the pipeline. Returns what was built; check diags.hasErrors() for the overall result.
BuildResult runBuild(const BuildRequest& request, Diagnostics& diags, const Log& log);

} // namespace kompou::pipeline
