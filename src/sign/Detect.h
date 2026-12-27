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
// and Apple's code signatures (sign/DetectApple.cpp), for macOS packages:
//
//   Mach-O    thin or universal ("fat") files: the LC_CODE_SIGNATURE load command of each slice points
//             at a SuperBlob (magic 0xfade0cc0) whose CMS blob (slot 0x10000, magic 0xfade0b01) holds
//             the PKCS#7 signature; ad hoc signatures (and the linker's) have none or an empty one
//             (Apple, "Code Signing Guide"; <kern/cs_blobs.h> of xnu).
//   bundles   a folder with Contents/Info.plist: Contents/_CodeSignature/CodeResources, and the main
//             executable (CFBundleExecutable) signed.
//   .pkg      the table of contents of the xar archive has a <signature> (or <x-signature>).
//
// "Signed" here means "has a well-formed PKCS#7 SignedData signature". Whether the signature is
// valid (digest, certificate chain) is for the `verify` command of signing.json.
#pragma once

#include <cstdint>
#include <map>
#include <set>
#include <string>
#include <vector>

namespace kompou::sign {

enum class Kind { None, Pe, Script, Msi, Cab, MachO, Bundle, Pkg, Dmg, Rpm };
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

/// True for the kinds of macOS code, packages and disk images (MachO, Bundle, Pkg, Dmg).
bool isAppleKind(Kind k);

/// An Apple code signature: none, ad hoc (digests only: the linker's, or `codesign -s -`), or made with a
/// certificate (a CMS signature).
enum class AppleSignature { None, AdHoc, Certificate };

struct MachOInfo {
    bool isMachO = false;
    size_t slices = 0;                                   // 1 for a thin file
    AppleSignature signature = AppleSignature::None;     // the weakest of the slices
    std::set<std::string> entitlements;                  // the keys in the signatures of all slices
};

/// Reads the headers of a Mach-O file, thin or universal. A file that is not one gives isMachO == false.
MachOInfo inspectMachO(const std::string& path);

/// The keys of the entitlements of the code at `path`, a Mach-O file or a bundle folder with everything in it: the path
/// relative to the bundle ("" for a Mach-O file) -> the keys. Code without entitlements is left out.
std::map<std::string, std::set<std::string>> entitlementsOf(const std::string& path, Kind kind);

/// The signature of a bundle folder (Contents/Info.plist): None without Contents/_CodeSignature/CodeResources,
/// else that of its main executable (CFBundleExecutable of an XML Info.plist, or the only file of
/// Contents/MacOS), or AdHoc when it has no executable.
AppleSignature bundleSignature(const std::string& dir);

/// The main executable of a bundle, relative to the bundle ("Contents/MacOS/Synth"), or "" when it has none.
/// `infoPlist` is the text of Contents/Info.plist; `files` the bundle's files, relative, with '/'.
std::string bundleExecutable(const std::string& infoPlist, const std::vector<std::string>& files);

/// True when a .pkg (xar) carries a signature in its table of contents.
bool pkgHasSignature(const std::string& path);

/// The code signature of a disk image (.dmg, UDIF): the SuperBlob that the koly trailer points to.
AppleSignature dmgSignature(const std::string& path);

/// True when the file of this kind carries a signature. For Apple's kinds that is a certificate's
/// signature; with `adHocCounts`, an ad hoc one is enough (MachO, Bundle). An .rpm: rpmHasSignature (sign/RpmPackage.h).
bool hasSignature(const std::string& path, Kind kind, bool adHocCounts = false);

} // namespace kompou::sign
