// Signing an .rpm (docs/linux.md#signing). The files in it are not signed one by one: the signature covers the header, which has
// the digest of the payload. It is an OpenPGP signature in the package's first structure, the signature, so that only this
// structure changes; the header and the payload stay as they were.
//
// With the gpg signer, gpg makes a detached signature of the header and Kompou puts it into the package: rpm is not needed, and
// it works on Windows and macOS too. The command signer signs the .rpm itself, for example with rpmsign.
#pragma once

#include "core/Diagnostics.h"
#include "sign/Config.h"
#include "sign/Secrets.h"
#include "sign/Signer.h"

#include <cstdint>
#include <optional>
#include <string>

namespace kompou::sign {

/// Signs a built .rpm in place, checks that it has a signature (KOMPOU0412) and runs the verify command.
/// A file that is not an .rpm or is damaged is KOMPOU0428, a signature that rpm cannot read KOMPOU0429, and an .rpm that is
/// signed already KOMPOU0421.
bool signRpm(const std::string& rpmPath, Signer& signer, const Config& config, const Secrets& secrets, Diagnostics& d, const Log& log);

/// True when an .rpm has an OpenPGP signature. False also for a file that is not an .rpm.
bool rpmHasSignature(const std::string& rpmPath);

/// The tag of rpm for a signature of the header: 268 for one made with an RSA key, 267 for the others (DSA, ECDSA, EdDSA).
/// nullopt, and `why`, when rpm would not take it: it reads one binary signature packet of version 4 with SHA-256 or longer.
std::optional<uint32_t> rpmSignatureTag(const std::string& signature, std::string& why);

} // namespace kompou::sign
