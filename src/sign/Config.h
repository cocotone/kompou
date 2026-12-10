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
// Relative paths are relative to the folder of signing.json. The schema is types/signing.schema.json.
#pragma once

#include "core/Diagnostics.h"

#include <string>
#include <vector>

namespace kompou::sign {

enum class SignerType { Jsign, Signtool, Command };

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
};

const char* signerName(SignerType t);

/// Reads and checks signing.json. Problems are KOMPOU0400-0404 and KOMPOU0411.
bool loadConfig(const std::string& path, Config& out, Diagnostics& d);

/// Splits a command written as one string into arguments: whitespace separates them, "..." and '...'
/// group (inside "...", \" is a quote); a backslash elsewhere is an ordinary character, so Windows
/// paths need no escaping. Nothing else is special: no shell is involved.
std::vector<std::string> splitTemplate(const std::string& text);

} // namespace kompou::sign
