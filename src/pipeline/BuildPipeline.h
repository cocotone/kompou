// The whole `kompou build` pipeline as one call, shared by the CLI and kompou-gui:
//
//   installer.ts --frontend--> definition JSON --FromJson--> IR --lint--> MSI back end --> .msi
//   (+ optional code signing, table dump, baseline upgrade check and ICE validation)
//                                                                   |--> macOS back end --> .pkg / .dmg
//                                                                   \--> Linux back end --> .deb / .rpm
//
// The target (`--target`) chooses the back end. The definition sees it through `target()`, so that
// one installer.ts can say per target what to install. The macOS and Linux back ends can be
// left out of kompou with the CMake options KOMPOU_MACOS_TARGETS and KOMPOU_LINUX_TARGETS (hasTarget).
//
// Progress messages ("built ...", "signed ...") go to the log callback; problems go to the
// diagnostics. Nothing is printed directly.
#pragma once

#include "core/Diagnostics.h"

#include <functional>
#include <optional>
#include <string>

#ifndef KOMPOU_MACOS_TARGETS
#define KOMPOU_MACOS_TARGETS 0
#endif
#ifndef KOMPOU_LINUX_TARGETS
#define KOMPOU_LINUX_TARGETS 0
#endif

namespace kompou::pipeline {

/// What `kompou build` writes: a Windows Installer package, a macOS installer package, a macOS disk
/// image that carries the installer package, a package of Debian and Ubuntu, or one of Fedora, RHEL and openSUSE.
enum class Target { Msi, Pkg, Dmg, Deb, Rpm };
constexpr Target kTargets[] = {Target::Msi, Target::Pkg, Target::Dmg, Target::Deb, Target::Rpm};

constexpr bool isMacos(Target t) { return t == Target::Pkg || t == Target::Dmg; }
constexpr bool isLinux(Target t) { return t == Target::Deb || t == Target::Rpm; }

/// "msi", "pkg", "dmg", "deb" or "rpm": the value of --target, of target() in a definition, and the file extension.
const char* targetName(Target t);

/// The target named by --target, or nullopt. It knows all of them in every build, so that a build without
/// one can say why it refuses them.
std::optional<Target> parseTarget(const std::string& name);

/// Whether this kompou writes the macOS targets (pkg, dmg). The CMake option KOMPOU_MACOS_TARGETS,
/// ON by default and in the releases, leaves them out when it is OFF (docs/macos.md).
constexpr bool kMacosTargets = KOMPOU_MACOS_TARGETS != 0;

/// Whether this kompou writes the Linux targets (deb, rpm). They are experimental: the CMake option KOMPOU_LINUX_TARGETS adds them, OFF by
/// default and in the releases (docs/linux.md).
constexpr bool kLinuxTargets = KOMPOU_LINUX_TARGETS != 0;

/// Whether this kompou can build `t`.
constexpr bool hasTarget(Target t) { return isMacos(t) ? kMacosTargets : isLinux(t) ? kLinuxTargets : true; }

/// Whether `t` may change in a minor version (docs/compatibility.md#experimental).
constexpr bool isExperimental(Target t) { return isLinux(t); }

/// KOMPOU0005: `what` ("--target pkg", "--stage pkg") needs the target `t`, which this kompou was built without.
void refuseTarget(const std::string& what, Target t, Diagnostics& d);

struct BuildRequest {
    Target target = Target::Msi;
    std::string entry;          // installer.ts / .js / .json (absolute or relative to the current folder)
    std::string outputPath;     // empty = <entry name>.<msi|pkg|dmg|deb|rpm> next to the entry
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
