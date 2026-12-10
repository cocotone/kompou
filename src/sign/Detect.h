// What a file is and whether it carries an Authenticode signature, read directly from the file
// (no signing tool, no Windows API), so that the same answer comes on every platform:
//
//   PE        "MZ", e_lfanew -> "PE\0\0", the optional header, and its Security data directory, which
//             points at WIN_CERTIFICATE structures (revision 0x0200, type PKCS_SIGNED_DATA) appended to
//             the file ("PE Format", Microsoft; "Windows Authenticode Portable Executable Signature
//             Format").
//   scripts   the signature block the signing tools append: "# SIG # Begin signature block" (.ps1,
//             .psm1, .psd1), "'' SIG '' ..." (.vbs), "// SIG // ..." (.js), <signature> (.wsf), in
//             UTF-8/ANSI or UTF-16LE.
//   cabinets  the reserved area of CFHEADER, where signed cabinets store the offset and size of the
//             PKCS#7 blob appended to the file.
//   packages  the "\005DigitalSignature" stream of the compound file.
//
// "Signed" here means "has a well-formed PKCS#7 SignedData signature". Whether the signature is
// valid (digest, certificate chain) is for the `verify` command of signing.json.
#pragma once

#include <cstdint>
#include <string>

namespace kompou::sign {

enum class Kind { None, Pe, Script, Msi, Cab };
const char* kindName(Kind k);

struct PeInfo {
    bool isPe = false;
    bool hasSignature = false;  // a PKCS#7 WIN_CERTIFICATE in the Security directory
    bool kernelMode = false;    // Subsystem IMAGE_SUBSYSTEM_NATIVE: a driver
    bool appendedData = false;  // bytes after the sections that are neither the certificate table nor symbols
    std::string signature;      // the PKCS#7 SignedData of the first WIN_CERTIFICATE
};

/// Reads the headers of a file. A file that is not a PE image gives isPe == false.
PeInfo inspectPe(const std::string& path);

/// True for the script extensions that are signed by extension (.ps1 .psm1 .psd1 .vbs .wsf), and for
/// .js when `includeJs` (JScript files are signed only when signing.include lists them).
bool isScriptExtension(const std::string& lowerExtension, bool includeJs);

/// True when the script has a signature block (the marker of its extension).
bool scriptHasSignature(const std::string& path);

/// The PKCS#7 signature of a signed cabinet, or "" (not a cabinet, or not signed).
std::string cabinetSignature(const std::string& path);

/// The content of the "\005DigitalSignature" stream of a Windows Installer package, or "".
std::string packageSignature(const std::string& path);

/// True when `der` is a ContentInfo of type signedData (1.2.840.113549.1.7.2).
bool isPkcs7SignedData(const std::string& der);

/// The DER of the certificate that made the first SignerInfo of a PKCS#7 SignedData (matched by
/// issuer and serial number; the first certificate when the signer is named by key identifier), or "".
std::string signerCertificate(const std::string& pkcs7);

/// True when the file of this kind carries a signature.
bool hasSignature(const std::string& path, Kind kind);

} // namespace kompou::sign
