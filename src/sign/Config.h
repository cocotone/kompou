// signing.json: how to sign on this machine or in this CI job (the definition's `signing` says what
// to sign). It names the signing tool, the key and the timestamp servers. Secrets are never written
// in it: keys ending in "Env" name the environment variables that hold them.
//
//   {
//     "signer": "jsign",                                   // jsign | signtool | command
//     "jsign": { "jar": "tools/jsign-7.6.jar" },
//     "keystore": { "type": "pkcs12", "file": "codesign.pfx", "passwordEnv": "CODESIGN_PFX_PASSWORD" },
//     "timestamp": { "urls": ["http://timestamp.example"], "retries": 3, "retryWait": 10 },  // or "none"
//     "verify": ["osslsigncode", "verify", "-CAfile", "root.pem", "-in", "{file}"]            // optional
//   }
//
// For macOS packages (--target pkg) the signer is rcodesign, quill or apple (codesign, productsign and
// notarytool of Xcode), with two certificates and an App Store Connect API key:
//
//   {
//     "signer": "rcodesign",
//     "rcodesign": { "path": "tools/rcodesign" },
//     "developerIdApplication": { "type": "pkcs12", "file": "app.p12", "passwordEnv": "APP_P12_PASSWORD" },
//     "developerIdInstaller": { "type": "pkcs12", "file": "installer.p12", "passwordEnv": "INSTALLER_P12_PASSWORD" },
//     "notarization": { "issuer": "<issuer id>", "keyId": "<key id>", "keyFile": "AuthKey_<key id>.p8" }
//   }
//
// Without developerIdApplication the code is signed ad hoc; without developerIdInstaller the .pkg is not
// signed. The timestamp is optional there: Apple's server by default.
//
// For .rpm packages (--target rpm) the signer is gpg, with a key of its keyring and without a timestamp:
//
//   {
//     "signer": "gpg",
//     "gpg": { "key": "<fingerprint>", "homedir": "keyring", "passphraseEnv": "GPG_PASSPHRASE" }  // the last two: optional
//   }
//
// Relative paths are relative to the folder of signing.json. The schema is types/signing.schema.json.
#pragma once

#include "core/Diagnostics.h"

#include <string>
#include <vector>

namespace kompou::sign {

enum class SignerType { Jsign, Signtool, Command, Rcodesign, Quill, Apple, Gpg };

/// rcodesign, quill and apple: the signers of macOS code and packages.
bool isAppleSigner(SignerType t);

/// A Developer ID certificate (developerIdApplication, developerIdInstaller).
struct AppleIdentity {
    bool present = false;
    std::string type;                 // pkcs12 (rcodesign, quill) | keychain (apple)
    std::string file, passwordEnv;    // pkcs12
    std::string identity, keychain;   // keychain: the name of the identity ("Developer ID Application: ..."), a keychain file
};

/// Notarization of the .pkg (submitted, waited for, the ticket stapled).
struct Notarization {
    bool present = false;
    std::string issuer, keyId, keyFile;  // App Store Connect API key (keyFile: the .p8)
    std::string keychainProfile;         // apple: credentials stored with `xcrun notarytool store-credentials`
    int maxWaitSeconds = 1800;
};

/// The key of the gpg signer (.rpm packages): in a keyring of gpg, never in a file that Kompou reads.
struct Gpg {
    std::string path;           // the executable (default: on PATH)
    std::string key;            // what gpg takes for --local-user: a fingerprint, a key id or a user id
    std::string homedir;        // the folder of the keyring (default: gpg's own)
    std::string passphraseEnv;  // default: gpg-agent has the passphrase or asks for it
};

struct Keystore {
    std::string type;  // pkcs12 | certStore | artifactSigning | esigner
    // pkcs12
    std::string file, passwordEnv, keyPasswordEnv, alias;
    // certStore (signtool)
    std::string thumbprint, store;
    bool machineStore = false;
    // artifactSigning (Azure Artifact Signing); esigner also uses endpoint
    std::string endpoint, account, profile, accessTokenEnv, dlib;
    // esigner (SSL.com eSigner); passwordEnv as above
    std::string credentialId, usernameEnv, totpSecretEnv;
};

struct Timestamp {
    bool none = false;              // "timestamp": "none" (test builds)
    std::vector<std::string> urls;  // RFC 3161 servers, tried in this order
    int retries = 3;                // attempts per server after the first
    int retryWait = 10;             // seconds between attempts
};

struct Config {
    std::string path;  // signing.json
    std::string dir;   // its folder
    SignerType signer = SignerType::Jsign;
    // jsign: java -jar <jar>, or an executable
    std::string jsignJar, java, jsignExecutable;
    // signtool
    std::string signtool;
    // command: argument templates (see sign/Signer.h)
    std::vector<std::string> commandSign, commandTimestamp;
    bool hasKeystore = false;
    Keystore keystore;
    Timestamp timestamp;
    std::vector<std::string> verify;  // argument template run on every signed file ({file})
    // rcodesign, quill: the executable (default: on PATH)
    std::string rcodesign, quill;
    AppleIdentity developerIdApplication, developerIdInstaller;
    Notarization notarization;
    Gpg gpg;
};

const char* signerName(SignerType t);

/// Reads and checks signing.json. Problems are KOMPOU0400-0404 and KOMPOU0411.
/// (Whether the signer suits the target is checked by the build: KOMPOU0421.)
bool loadConfig(const std::string& path, Config& out, Diagnostics& d);

/// Splits a command written as one string into arguments: whitespace separates them, "..." and '...'
/// group (inside "...", \" is a quote); a backslash elsewhere is an ordinary character, so Windows
/// paths need no escaping. Nothing else is special: no shell is involved.
std::vector<std::string> splitTemplate(const std::string& text);

} // namespace kompou::sign
