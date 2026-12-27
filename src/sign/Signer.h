// The signing tools behind one interface. Kompou decides what to sign and in which order
// (sign/Stages.h); a Signer only signs the files it is given, in place.
//
// Every tool runs without a shell: the arguments are an array (core/Process.h), and .bat/.cmd files
// are refused because Windows would run them through cmd.exe (KOMPOU0408). Secrets reach the tools
// through their environment whenever the tool can read them from there; whatever Kompou prints is
// masked (sign/Secrets.h).
//
//   jsign     java -jar jsign.jar (or a jsign executable): PKCS#12 files, Azure Artifact Signing
//             (TRUSTEDSIGNING), SSL.com eSigner (ESIGNER); PE, scripts, MSI, CAB; every platform.
//             Passwords and tokens are passed as "env:NAME". Timestamp servers: --tsaurl a,b with
//             --tsretries / --tsretrywait (jsign moves on to the next server).
//   signtool  Windows SDK signtool.exe: PKCS#12 files (/f /p: the password is on its command line),
//             the certificate store (/sha1), Azure Artifact Signing (/dlib /dmdf). It signs without a
//             timestamp, then `signtool timestamp /tr` tries the servers in turn, so that a failing
//             server never repeats the (billed) signing.
//   command   any tool, from an argument template with placeholders:
//               {files}         one argument per file (an argument of its own; one run for all files)
//               {file}          the file (one run per file)
//               {description}   the name shown by UAC     {url}  the product URL
//               {kind}          pe | script | msi | cab | rpm ...   {timestampUrl}  the current timestamp server
//               {env:NAME}      the value of an environment variable (masked in the output)
//             With {timestampUrl} in the sign command, the whole command is retried with the next
//             server; a separate "timestamp" command avoids repeating the signing.
//
// For macOS packages (Mach-O files, bundles, the .pkg; docs/signing.md#macos-packages):
//
//   rcodesign  rcodesign (apple-codesign, pinned at 0.29.0 in CI) on every platform: Mach-O files and
//              bundles with the Developer ID Application certificate and the hardened runtime, the .pkg with
//              the Developer ID Installer certificate; notarization with an App Store Connect API key
//              (notary-submit --staple). rcodesign reads the .p12 password only from its command line or a
//              file: Kompou writes it into a file that only the user can read, in a folder of its own, and
//              removes it when the run ends.
//   quill      quill (anchore/quill): Mach-O files only, not bundles and not the .pkg (KOMPOU0421). The .p12
//              and its password reach it through its environment (QUILL_SIGN_P12, QUILL_SIGN_PASSWORD).
//   apple      codesign, productsign and notarytool/stapler of Xcode, on a Mac, with identities from a
//              keychain. Bundles are signed from the inside out: the Mach-O files and nested bundles first.
//
// For .rpm packages (docs/linux.md#signing):
//
//   gpg        GnuPG on every platform, with a key of its keyring. It makes a detached signature of the package's header, which
//              Kompou puts into the package (sign/RpmPackage.h). gpg-agent has the passphrase, or passphraseEnv names it: then
//              gpg reads it from a file as rcodesign does.
//
// Without developerIdApplication, Mach-O files and bundles are signed ad hoc (digests only).
#pragma once

#include "core/Diagnostics.h"
#include "core/Process.h"
#include "sign/Config.h"
#include "sign/Detect.h"
#include "sign/Secrets.h"

#include <filesystem>
#include <functional>
#include <memory>
#include <string>
#include <vector>

namespace kompou::sign {

struct SignContext {
    Kind kind = Kind::Pe;
    std::string description;  // shown by UAC for packages (jsign --name, signtool /d)
    std::string url;
    bool replace = false;     // replace existing signatures (alreadySigned: "replace", the CA host)
    bool append = false;      // add a signature to the existing ones (alreadySigned: "append")
};

/// One run of a tool.
struct Invocation {
    std::string exe;
    std::vector<std::string> args;
    EnvironmentOverrides env;
};

using Runner = std::function<ProcessResult(const Invocation&)>;
using Log = std::function<void(const std::string&)>;

class Signer {
public:
    virtual ~Signer() = default;
    virtual const char* name() const = 0;
    /// Signs `files` (all of one kind) in place. Returns false with diagnostics when it failed.
    virtual bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) = 0;
    /// Writes a signature of `file` to the file `signature` and leaves `file` as it is (gpg; KOMPOU0421 for the others).
    virtual bool signDetached(const std::string& file, const std::string& signature, Diagnostics& d);
    /// True when Mach-O files and bundles are signed ad hoc (Apple's signers without developerIdApplication).
    virtual bool adHoc() const { return false; }
    /// Notarizes a signed .pkg or .dmg: submits it to Apple, waits for the result and staples the ticket to it.
    /// Fails with KOMPOU0422 (KOMPOU0421 for a signer that cannot notarize).
    virtual bool notarize(const std::string& file, Diagnostics& d);
};

/// Why the signer of `config` cannot sign files of this kind (KOMPOU0421), or "" when it can: jsign and
/// signtool sign Windows files, rcodesign and apple macOS code and packages, quill Mach-O files; the command
/// signer takes every kind.
std::string unsupportedKind(const Config& config, Kind kind);

struct SignerOptions {
    Runner runner;                       // default: runProcess
    Log log;                             // the command lines run (masked)
    std::function<void(int)> sleep;      // seconds between timestamp attempts; default: sleep
    std::string workDir;                 // for files a tool needs (signtool's metadata.json)
    bool checkTools = true;              // false: do not look for the executables (tests give paths)
};

/// Creates the signer of signing.json: finds the tool (KOMPOU0407, KOMPOU0408) and reads the secrets
/// it needs (KOMPOU0406). Returns null with diagnostics on problems.
std::unique_ptr<Signer> makeSigner(const Config& config, Secrets& secrets, const SignerOptions& options, Diagnostics& d);

/// Finds an executable: a path (relative to `baseDir`), or a name on PATH (on Windows also with .exe).
/// Empty when not found.
std::string findExecutable(const std::string& nameOrPath, const std::string& baseDir);

/// True for .bat and .cmd files, which Windows runs through cmd.exe.
bool isBatchFile(const std::string& path);

/// The paths that name `inner`, code in `bundle`, in the scoped arguments of rcodesign (--code-signature-flags <path>:runtime),
/// which ignores a path that it does not know. It compares text: the separator of the system, but '/' after a nested bundle.
/// Two when they differ, since it does not sign every folder with an Info.plist as a bundle. `separator` is for tests.
std::vector<std::string> rcodesignPaths(const std::string& bundle, const std::string& inner,
                                        char separator = char(std::filesystem::path::preferred_separator));

/// Splits files into batches whose command lines stay well below the Windows limit (32767 characters).
std::vector<std::vector<std::string>> batches(const std::vector<std::string>& files, size_t fixedLength);

} // namespace kompou::sign
