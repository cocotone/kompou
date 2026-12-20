// Code signing of a macOS package (--target pkg; docs/signing.md#macos-packages): what is signed, the
// staging folder, and the package built from the signed copies.
//
// The candidates come from the lowered product (pkg::lower), whose payload says where each file goes:
//
//   bundles   a folder of the payload with Contents/Info.plist (.app, .vst3, .component, .clap, ...) that
//             is not inside another bundle: signed as a whole, the nested bundles and Mach-O files with it
//             (D7). Staged as a folder; signing adds files (Contents/_CodeSignature/CodeResources), which
//             go into every component package that has the bundle's Info.plist.
//   Mach-O    files outside bundles whose headers are Mach-O, thin or universal
//   others    not signed
//
// Code gets the hardened runtime and a timestamp; without a Developer ID Application certificate it is
// signed ad hoc. A signature made with a certificate counts as "already signed" (alreadySigned), an ad hoc
// one (the linker's) does not. Apple's signatures cannot be appended to (alreadySigned: "append" is
// KOMPOU0421).
//
// The steps are those of .msi builds, with --target pkg and `kompou sign --stage pkg`:
//
//   kompou stage installer.ts --target pkg -o staging
//   kompou sign --stage payload staging --signing signing.json
//   kompou build installer.ts --target pkg --payload staging
//   kompou sign --stage pkg out.pkg --signing signing.json      (the .pkg, then notarization)
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "pkg/Lower.h"
#include "sign/Config.h"
#include "sign/Plan.h"
#include "sign/Secrets.h"
#include "sign/Signer.h"
#include "sign/Stage.h"

#include <string>
#include <vector>

namespace kompou::sign {

/// Decides for each bundle and Mach-O file of the product. `baseDir` is the folder of installer.ts (the
/// paths shown and matched by include/exclude are relative to it). Reports KOMPOU0414, KOMPOU0421 and
/// KOMPOU0424.
std::vector<PlanEntry> makeMacPlan(const pkg::Product& product, const std::string& baseDir, const ir::Signing& policy, Diagnostics& d);

/// Plans and, unless `planOnly`, copies the files to sign into `dir` (bundles as folders).
bool prepareMacStage(const ir::Package& pkg, const pkg::Product& product, const std::string& dir, bool planOnly, Stage& out,
                     Diagnostics& d);

/// Points the product at the signed copies (KOMPOU0418, KOMPOU0419, KOMPOU0412).
bool applyMacStage(pkg::Product& product, const std::string& baseDir, const Stage& stage, Diagnostics& d);

/// Signs a built .pkg with the Developer ID Installer certificate, notarizes it and staples the ticket when
/// signing.json has "notarization", and checks the signature (KOMPOU0412) and runs the verify command.
/// Without the certificate the .pkg stays unsigned (KOMPOU0423).
/// With `notarize` false (a .pkg inside a .dmg) it is only signed: the notarization of the .dmg covers it.
bool signMacPackage(const std::string& pkgPath, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d,
                    const Log& log, bool notarize = true);

/// Signs a built .dmg with the Developer ID Application certificate, notarizes it (with the packages inside) and
/// staples the ticket when signing.json has "notarization", and checks the signature (KOMPOU0412) and runs the
/// verify command. Without the certificate the .dmg stays unsigned (KOMPOU0423).
bool signDiskImage(const std::string& dmgPath, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d,
                   const Log& log);

/// What `--dry-run` says after the plan: the .pkg and its notarization (`dmgPath`: the .dmg with the .pkg inside, and the
/// notarization of the .dmg; `uninstallerPath`: the uninstaller inside it, "" for none).
std::string macPackageStep(const Config* config, const std::string& pkgPath, const std::string& dmgPath = {},
                           const std::string& uninstallerPath = {});

} // namespace kompou::sign
