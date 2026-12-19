// The staging folder: where the payload is signed. Input files are never changed; the files to sign
// are copied here and signed here, and the package is built from these copies.
//
//   <staging>/kompou-stage.json      the plan (sign/Plan.h) and the state of the payload
//   <staging>/files/<origin>/<n>/... the copies (origin: file, binary, cahost)
//
// The order is fixed: payload (here) -> cabinets and package (kompou build) -> the package itself
// (sign/Package.h). The steps run in one `kompou build --signing`, or one by one, so that a CI job
// that holds the signing credentials runs nothing but the signing:
//
//   kompou stage installer.ts -o staging          (no secrets)
//   kompou sign --stage payload staging           (credentials; reads only the staging folder)
//   kompou build installer.ts --payload staging   (no secrets)
//   kompou sign --stage msi out.msi --payload staging   (credentials)
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "sign/Config.h"
#include "sign/Plan.h"
#include "sign/Secrets.h"
#include "sign/Signer.h"

#include <string>
#include <vector>

namespace kompou::sign {

constexpr const char* kStageFile = "kompou-stage.json";

struct Stage {
    std::string dir;  // absolute
    std::string target = "msi";  // msi | pkg: what the payload is for
    std::string productName, productVersion;
    ir::Signing policy;          // description resolved (product.name by default)
    bool payloadSigned = false;  // `kompou sign --stage payload` finished and verified
    bool adHoc = false;          // pkg: the code was signed ad hoc (no Developer ID Application certificate)
    std::vector<PlanEntry> entries;
};

/// Plans the signing of a package and, unless `planOnly`, copies the files to sign into `dir`
/// (a new folder, or a staging folder from before, which is emptied). KOMPOU0417 for folder problems.
bool prepareStage(const ir::Package& pkg, const std::string& caHost, const std::string& dir, bool planOnly, Stage& out,
                  Diagnostics& d);

bool writeStage(const Stage& stage, Diagnostics& d);
bool readStage(const std::string& dir, Stage& out, Diagnostics& d);

/// Signs the staged copies (grouped by kind, so that a tool signs many files per run), copies the
/// signed file to the files with the same content, then verifies every one (KOMPOU0412, KOMPOU0413;
/// KOMPOU0426 for macOS code that lost its entitlements)
/// and records the result in the stage.
bool signPayload(Stage& stage, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d, const Log& log);

/// Points the package at the signed copies. Checks that the payload was signed (KOMPOU0419) and that
/// the definition and its files are the ones staged (KOMPOU0418). `caHost` is the fresh private copy
/// of the CA host (compared with the staged one) and becomes the staged, signed copy.
bool applyStage(ir::Package& pkg, const Stage& stage, std::string& caHost, Diagnostics& d);

/// Runs signing.json's "verify" command on a signed file (KOMPOU0413). True when there is none.
bool runVerifyCommand(const Config& config, const std::string& file, const Secrets& secrets, Diagnostics& d, const Log& log);

/// The SHA-256 of a folder's files: of the sorted lines "<relative path>\t<SHA-256 of the file>\n".
std::string treeSha256(const std::string& dir);

/// The plan for the log, with a heading.
void logPlan(const Stage& stage, const Log& log);

} // namespace kompou::sign
