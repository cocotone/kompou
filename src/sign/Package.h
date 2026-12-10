// Signing the package: its external cabinets, then the .msi itself, then a check of everything.
//
// External cabinets are signed before the package is finished. With signing.verifyExternalCabinets
// (the default) Kompou records each cabinet's signer certificate in MsiDigitalCertificate and
// MsiDigitalSignature, so that Windows Installer checks the cabinet's signature when it opens it;
// without those rows Windows Installer does not look at the signature at all. Embedded cabinets are
// streams of the package and covered by the package's own signature.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "msi/Tables.h"
#include "sign/Config.h"
#include "sign/Secrets.h"
#include "sign/Signer.h"
#include "sign/Stage.h"

#include <string>
#include <vector>

namespace kompou::sign {

/// The hook of msi::BuildOptions for `kompou build --signing`: signs the external cabinets (in the
/// build's work folder) and adds the MsiDigitalCertificate / MsiDigitalSignature rows to the database
/// before it is written.
bool signCabinetsBeforeWrite(const std::vector<std::string>& cabinets, msi::Database& db, Signer& signer,
                             const ir::Signing& policy, const std::string& workDir, Diagnostics& d, const Log& log);

/// Signs a built package: its external cabinets (unless `cabinetsSigned`; with the signature rows when
/// the policy asks for them: the package is changed in place, which needs Windows Installer, KOMPOU0420),
/// then the package, then verifies the result (verifyPackage).
bool signPackage(const std::string& msiPath, const Stage* stage, const ir::Signing& policy, Signer& signer, const Config& config,
                 const Secrets& secrets, bool cabinetsSigned, Diagnostics& d, const Log& log);

/// Checks a signed package: the package signature, the external cabinets, and with a stage, the files
/// inside it: each signed file of the plan is in the package in its signed form, and no input that
/// was to be signed got in unsigned (KOMPOU0412). Runs the verify command (KOMPOU0413).
bool verifyPackage(const std::string& msiPath, const Stage* stage, const Config& config, const Secrets& secrets, Diagnostics& d,
                   const Log& log);

/// The external cabinets of a package: the files next to it that its Media table names.
std::vector<std::string> packageCabinets(const std::string& msiPath);

/// The ProductName of a package ("" when it cannot be read).
std::string packageProductName(const std::string& msiPath);

} // namespace kompou::sign
