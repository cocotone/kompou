#include "sign/Config.h"

#include "core/Text.h"
#include "sign/Secrets.h"

#include <choc/text/choc_JSON.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <set>
#include <tuple>
#include <sstream>

namespace fs = std::filesystem;
using choc::value::ValueView;

namespace kompou::sign {

namespace {

size_t editDistance(const std::string& a, const std::string& b) {
    std::vector<size_t> prev(b.size() + 1), cur(b.size() + 1);
    for (size_t j = 0; j <= b.size(); ++j) prev[j] = j;
    for (size_t i = 1; i <= a.size(); ++i) {
        cur[0] = i;
        for (size_t j = 1; j <= b.size(); ++j) {
            size_t cost = std::tolower(a[i - 1]) == std::tolower(b[j - 1]) ? 0 : 1;
            cur[j] = std::min({prev[j] + 1, cur[j - 1] + 1, prev[j - 1] + cost});
        }
        std::swap(prev, cur);
    }
    return prev[b.size()];
}

/// Keys that would hold a secret itself instead of naming its environment variable.
bool isSecretKey(const std::string& key) {
    static const std::set<std::string> keys = {"password", "storepass", "keypass", "keypassword", "token", "accesstoken", "passphrase",
                                               "secret", "totpsecret", "clientsecret", "pin", "username"};
    return keys.count(toLowerAscii(key)) != 0;
}

/// One object of signing.json with unknown-key detection (as the definition reader does).
class Obj {
public:
    Obj(const ValueView& v, std::string where, Diagnostics& d, std::initializer_list<const char*> known)
        : v_(v), where_(std::move(where)), d_(d) {
        if (!v.isObject()) {
            d_.error("KOMPOU0403", where_, "expected an object", "Use { ... } here (see types/signing.schema.json).");
            ok_ = false;
            return;
        }
        std::set<std::string> k(known.begin(), known.end());
        for (uint32_t i = 0; i < v.size(); ++i) {
            std::string key = v.getObjectMemberAt(i).name;
            if (k.count(key) || key == "$schema" || key == "$comment") continue;  // JSON Schema keywords
            if (isSecretKey(key)) {
                d_.error("KOMPOU0402", at(key), "'" + key + "' would put a secret into signing.json",
                         "Remove it. Put the secret in an environment variable and write the variable's name in a key\n"
                         "ending in \"Env\" (for example \"passwordEnv\": \"CODESIGN_PFX_PASSWORD\").");
                continue;
            }
            std::string best;
            size_t bestD = 99;
            for (auto& c : k) {
                auto dist = editDistance(key, c);
                if (dist < bestD) {
                    bestD = dist;
                    best = c;
                }
            }
            d_.error("KOMPOU0401", at(key), "unknown key '" + key + "'",
                     bestD <= 3 ? "Did you mean '" + best + "'?" : "Allowed keys: " + join({k.begin(), k.end()}, ", "));
        }
    }

    bool ok() const { return ok_; }
    std::string at(const std::string& key) const { return where_ + "." + key; }
    bool has(const char* key) const { return ok_ && v_.hasObjectMember(key) && !v_[key].isVoid(); }
    ValueView get(const char* key) const { return v_[key]; }

    std::string str(const char* key, bool required = false) {
        if (!has(key)) {
            if (required) d_.error("KOMPOU0403", at(key), "'" + std::string(key) + "' is required", "Add \"" + std::string(key) + "\".");
            return {};
        }
        if (v_[key].isString()) return std::string(v_[key].getString());
        d_.error("KOMPOU0403", at(key), "expected a string", "Use a string value.");
        return {};
    }
    /// An environment variable name.
    std::string envName(const char* key, bool required = false) {
        std::string v = str(key, required);
        bool valid = !v.empty() && std::all_of(v.begin(), v.end(), [](char c) {
            return (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '_';
        });
        if (!v.empty() && !valid)
            d_.error("KOMPOU0402", at(key), "'" + std::string(key) + "' must be the name of an environment variable",
                     "Write the variable's name (letters, digits and _), not its value; the value stays in the environment.");
        return v;
    }
    int integer(const char* key, int def, int min, int max) {
        if (!has(key)) return def;
        auto x = v_[key];
        if (x.isInt() || (x.isFloat() && x.getFloat64() == double(int64_t(x.getFloat64())))) {
            int64_t n = x.isInt() ? x.getInt64() : int64_t(x.getFloat64());
            if (n >= min && n <= max) return int(n);
        }
        d_.error("KOMPOU0403", at(key), "expected a whole number from " + std::to_string(min) + " to " + std::to_string(max),
                 "Use a number in that range.");
        return def;
    }
    bool boolean(const char* key, bool def) {
        if (!has(key)) return def;
        if (v_[key].isBool()) return v_[key].getBool();
        d_.error("KOMPOU0403", at(key), "expected true or false", "Use a boolean value.");
        return def;
    }
    /// An argument template: one string (split by splitTemplate) or an array of strings.
    std::vector<std::string> args(const char* key) {
        if (!has(key)) return {};
        auto x = v_[key];
        if (x.isString()) return splitTemplate(std::string(x.getString()));
        std::vector<std::string> out;
        if (x.isArray()) {
            for (uint32_t i = 0; i < x.size(); ++i) {
                if (!x[i].isString()) {
                    out.clear();
                    break;
                }
                out.emplace_back(x[i].getString());
            }
        }
        if (out.empty())
            d_.error("KOMPOU0403", at(key), "expected a command: a string or a non-empty array of strings",
                     "e.g. [\"mysign\", \"--desc\", \"{description}\", \"{files}\"]");
        return out;
    }

private:
    ValueView v_;
    std::string where_;
    Diagnostics& d_;
    bool ok_ = true;
};

std::string resolvePath(const std::string& dir, const std::string& p) {
    if (p.empty()) return p;
    auto path = fs::u8path(p);
    return (path.is_absolute() ? path : fs::u8path(dir) / path).lexically_normal().u8string();
}

/// A program: a bare name ("java") is looked up on PATH when the signer starts; a path is resolved like a file.
std::string resolveProgram(const std::string& dir, const std::string& p) {
    if (p.find_first_of("/\\") == std::string::npos) return p;
    return resolvePath(dir, p);
}

/// Checks the placeholders of an argument template (KOMPOU0411).
void checkTemplate(const std::vector<std::string>& args, const std::string& where, bool timestampTemplate,
                   const Config& c, Diagnostics& d) {
    if (args.empty()) return;
    static const std::set<std::string> known = {"file", "files", "description", "url", "kind", "timestampUrl"};
    bool file = false, files = false, ts = false;
    for (size_t i = 0; i < args.size(); ++i) {
        const auto& a = args[i];
        for (size_t p = a.find('{'); p != std::string::npos; p = a.find('{', p + 1)) {
            size_t e = a.find('}', p);
            if (e == std::string::npos) break;
            std::string name = a.substr(p + 1, e - p - 1);
            if (startsWith(name, "env:") && name.size() > 4) continue;
            if (!known.count(name)) {
                d.error("KOMPOU0411", where + "[" + std::to_string(i) + "]", "unknown placeholder {" + name + "}",
                        "Use {file}, {files}, {description}, {url}, {kind}, {timestampUrl} or {env:NAME}.");
                continue;
            }
            if (name == "file") file = true;
            if (name == "timestampUrl") ts = true;
            if (name == "files") {
                files = true;
                if (a != "{files}")
                    d.error("KOMPOU0411", where + "[" + std::to_string(i) + "]", "{files} must be an argument of its own",
                            "{files} becomes one argument per file. Write it alone, or use {file} inside an argument (one run per file).");
            }
        }
    }
    if (!file && !files)
        d.error("KOMPOU0411", where, "the command names no file to sign", "Add {files} (all files in one run) or {file} (one run per file).");
    if (file && files)
        d.error("KOMPOU0411", where, "the command uses both {file} and {files}", "Use one of them.");
    if (ts && c.timestamp.none)
        d.error("KOMPOU0411", where, "the command uses {timestampUrl}, but \"timestamp\" is \"none\"",
                "Give timestamp servers in \"timestamp\", or remove {timestampUrl} from the command.");
    if (timestampTemplate && !ts)
        d.error("KOMPOU0411", where, "the timestamp command does not use {timestampUrl}",
                "Add {timestampUrl} where the tool takes the server URL.");
}

} // namespace

const char* signerName(SignerType t) {
    switch (t) {
    case SignerType::Jsign: return "jsign";
    case SignerType::Signtool: return "signtool";
    case SignerType::Rcodesign: return "rcodesign";
    case SignerType::Quill: return "quill";
    case SignerType::Apple: return "apple";
    case SignerType::Gpg: return "gpg";
    default: return "command";
    }
}

bool isAppleSigner(SignerType t) { return t == SignerType::Rcodesign || t == SignerType::Quill || t == SignerType::Apple; }

std::vector<std::string> splitTemplate(const std::string& text) {
    std::vector<std::string> out;
    std::string cur;
    bool inWord = false;
    for (size_t i = 0; i < text.size(); ++i) {
        char c = text[i];
        if (c == ' ' || c == '\t' || c == '\r' || c == '\n') {
            if (inWord) out.push_back(cur);
            cur.clear();
            inWord = false;
        } else if (c == '"') {
            inWord = true;
            for (++i; i < text.size() && text[i] != '"'; ++i) {
                if (text[i] == '\\' && i + 1 < text.size() && text[i + 1] == '"') ++i;
                cur += text[i];
            }
        } else if (c == '\'') {
            inWord = true;
            for (++i; i < text.size() && text[i] != '\''; ++i) cur += text[i];
        } else {
            inWord = true;
            cur += c;
        }
    }
    if (inWord) out.push_back(cur);
    return out;
}

namespace {

/// developerIdApplication / developerIdInstaller.
void loadIdentity(Obj& o, const char* key, const Config& c, AppleIdentity& id, Diagnostics& d) {
    if (!o.has(key)) return;
    std::string where = o.at(key);
    auto v = o.get(key);
    std::string type = v.isObject() && v.hasObjectMember("type") && v["type"].isString() ? std::string(v["type"].getString()) : "";
    id.present = true;
    id.type = type;
    if (type == "pkcs12") {
        Obj x(v, where, d, {"type", "file", "passwordEnv"});
        if (x.ok()) {
            id.file = resolvePath(c.dir, x.str("file", true));
            id.passwordEnv = x.envName("passwordEnv", true);
        }
    } else if (type == "keychain") {
        Obj x(v, where, d, {"type", "identity", "keychain"});
        if (x.ok()) {
            id.identity = x.str("identity", true);
            id.keychain = resolvePath(c.dir, x.str("keychain"));
        }
    } else {
        d.error("KOMPOU0403", where + ".type", type.empty() ? "the certificate has no \"type\"" : "unknown certificate type '" + type + "'",
                "Use \"pkcs12\" (a .p12 file, for rcodesign and quill) or \"keychain\" (an identity in a keychain, for apple).");
        return;
    }
    if (!isAppleSigner(c.signer)) {
        d.error("KOMPOU0403", where, std::string("the ") + signerName(c.signer) + " signer does not use \"" + key + "\"",
                "Developer ID certificates sign macOS packages: use \"signer\": \"rcodesign\", \"quill\" or \"apple\".");
    } else if (c.signer == SignerType::Apple && type != "keychain") {
        d.error("KOMPOU0403", where + ".type", "the apple signer takes identities from a keychain",
                "Import the .p12 into a keychain (security import) and give \"type\": \"keychain\", \"identity\": \"Developer ID ...\",\n"
                "or sign with \"signer\": \"rcodesign\", which reads .p12 files.");
    } else if (c.signer != SignerType::Apple && type != "pkcs12") {
        d.error("KOMPOU0403", where + ".type", std::string(signerName(c.signer)) + " reads the certificate from a .p12 file",
                "Give \"type\": \"pkcs12\", \"file\" and \"passwordEnv\", or use \"signer\": \"apple\" for a keychain.");
    }
}

/// The keys of the macOS signers: rcodesign, quill, the certificates and notarization.
void loadApple(Obj& o, Config& c, Diagnostics& d) {
    const bool apple = isAppleSigner(c.signer);
    const std::tuple<const char*, SignerType, std::string*> tools[] = {{"rcodesign", SignerType::Rcodesign, &c.rcodesign},
                                                                       {"quill", SignerType::Quill, &c.quill}};
    for (auto& [key, type, target] : tools) {
        if (!o.has(key)) continue;
        Obj x(o.get(key), o.at(key), d, {"path"});
        if (x.ok()) *target = resolveProgram(c.dir, x.str("path"));
        if (c.signer != type)
            d.error("KOMPOU0403", o.at(key), std::string("\"") + key + "\" is for \"signer\": \"" + key + "\"",
                    std::string("Remove it, or set \"signer\": \"") + key + "\".");
    }
    loadIdentity(o, "developerIdApplication", c, c.developerIdApplication, d);
    loadIdentity(o, "developerIdInstaller", c, c.developerIdInstaller, d);
    if (c.signer == SignerType::Quill && c.developerIdInstaller.present)
        d.error("KOMPOU0403", o.at("developerIdInstaller"), "quill does not sign installer packages",
                "quill signs Mach-O files only. Use \"signer\": \"rcodesign\" (or \"apple\" on a Mac) to sign the .pkg too.");

    if (!o.has("notarization")) return;
    auto& n = c.notarization;
    n.present = true;
    Obj x(o.get("notarization"), o.at("notarization"), d, {"issuer", "keyId", "keyFile", "keychainProfile", "maxWaitSeconds"});
    if (!x.ok()) return;
    n.keychainProfile = x.str("keychainProfile");
    bool key = x.has("issuer") || x.has("keyId") || x.has("keyFile");
    if (!n.keychainProfile.empty() && key)
        d.error("KOMPOU0403", o.at("notarization"), "give either an API key or \"keychainProfile\", not both", "Remove one of them.");
    if (n.keychainProfile.empty()) {
        n.issuer = x.str("issuer", true);
        n.keyId = x.str("keyId", true);
        n.keyFile = resolvePath(c.dir, x.str("keyFile", true));
    } else if (c.signer != SignerType::Apple) {
        d.error("KOMPOU0403", x.at("keychainProfile"), "\"keychainProfile\" is for the apple signer (notarytool)",
                "Give the App Store Connect API key: \"issuer\", \"keyId\" and \"keyFile\" (the .p8 file).");
    }
    n.maxWaitSeconds = x.integer("maxWaitSeconds", 1800, 60, 86400);
    if (!apple) {
        d.error("KOMPOU0403", o.at("notarization"), std::string("the ") + signerName(c.signer) + " signer does not notarize",
                "Notarization is for macOS packages: use \"signer\": \"rcodesign\" or \"apple\".");
        return;
    }
    if (c.signer == SignerType::Quill)
        d.error("KOMPOU0403", o.at("notarization"), "quill cannot notarize a .pkg, since it cannot sign one",
                "Use \"signer\": \"rcodesign\" (or \"apple\" on a Mac).");
    else if (!c.developerIdApplication.present || !c.developerIdInstaller.present)
        d.error("KOMPOU0403", o.at("notarization"), "notarization needs both Developer ID certificates",
                "Apple notarizes only a .pkg signed with \"developerIdInstaller\" whose code is signed with\n"
                "\"developerIdApplication\". Add the missing one, or remove \"notarization\" for a build that is not notarized.");
    if (c.timestamp.none)
        d.error("KOMPOU0403", o.at("notarization"), "notarization needs timestamps, but \"timestamp\" is \"none\"",
                "Remove \"timestamp\" (Apple's server is used) or give a server.");
}

} // namespace

bool loadConfig(const std::string& path, Config& c, Diagnostics& d) {
    size_t before = d.count(Severity::Error);
    std::error_code ec;
    auto p = fs::absolute(fs::u8path(path), ec);
    c.path = p.u8string();
    c.dir = p.parent_path().u8string();
    std::ifstream f(p, std::ios::binary);
    if (!f) {
        d.error("KOMPOU0400", path, "the signing configuration " + path + " was not found",
                "Check the path given to --signing. See docs/signing.md for examples.");
        return false;
    }
    std::stringstream ss;
    ss << f.rdbuf();
    std::string text = ss.str();
    if (startsWith(text, "\xEF\xBB\xBF")) text = text.substr(3);
    choc::value::Value root;
    try {
        root = choc::json::parse(text);
    } catch (const std::exception& e) {
        d.error("KOMPOU0400", path, std::string("signing.json is not valid JSON: ") + e.what(), "Fix the JSON syntax.");
        return false;
    }
    Obj o(root, "signing.json", d,
          {"signer", "jsign", "signtool", "command", "keystore", "timestamp", "verify", "rcodesign", "quill", "developerIdApplication",
           "developerIdInstaller", "notarization", "gpg"});
    if (!o.ok()) return false;

    std::string signer = o.str("signer", true);
    if (signer == "jsign") c.signer = SignerType::Jsign;
    else if (signer == "signtool") c.signer = SignerType::Signtool;
    else if (signer == "command") c.signer = SignerType::Command;
    else if (signer == "rcodesign") c.signer = SignerType::Rcodesign;
    else if (signer == "quill") c.signer = SignerType::Quill;
    else if (signer == "apple") c.signer = SignerType::Apple;
    else if (signer == "gpg") c.signer = SignerType::Gpg;
    else if (!signer.empty())
        d.error("KOMPOU0403", "signing.json.signer", "unknown signer '" + signer + "'",
                "Use \"jsign\", \"signtool\" or \"command\" (Windows Installer packages), \"rcodesign\", \"quill\" or\n"
                "\"apple\" (macOS packages), or \"gpg\" (.rpm packages).");
    const bool apple = isAppleSigner(c.signer), gpg = c.signer == SignerType::Gpg;

    // The timestamp first: the command templates are checked against it.
    if (gpg) {
        if (o.has("timestamp"))
            d.error("KOMPOU0403", "signing.json.timestamp", "the gpg signer does not use \"timestamp\"",
                    "Remove it: an OpenPGP signature has no timestamp of a server, and rpm needs none.");
    } else if (!o.has("timestamp")) {
        // Apple's signers use Apple's timestamp server unless told otherwise.
        if (!apple)
            d.error("KOMPOU0404", "signing.json.timestamp", "no timestamp servers are configured",
                "Add \"timestamp\": { \"urls\": [\"<RFC 3161 server>\"] }. Without a timestamp a signature stops being\n"
                "valid when the certificate expires. For test builds only, write \"timestamp\": \"none\".");
    } else if (o.get("timestamp").isString()) {
        if (std::string(o.get("timestamp").getString()) == "none") c.timestamp.none = true;
        else
            d.error("KOMPOU0403", "signing.json.timestamp", "\"timestamp\" is an object or \"none\"",
                    "Use { \"urls\": [...] }, or \"none\" for test builds.");
    } else {
        Obj t(o.get("timestamp"), "signing.json.timestamp", d, {"urls", "retries", "retryWait"});
        if (t.ok()) {
            if (t.has("urls") && t.get("urls").isArray()) {
                auto u = t.get("urls");
                for (uint32_t i = 0; i < u.size(); ++i)
                    if (u[i].isString() && startsWith(toLowerAscii(std::string(u[i].getString())), "http"))
                        c.timestamp.urls.emplace_back(u[i].getString());
                    else
                        d.error("KOMPOU0403", t.at("urls") + "[" + std::to_string(i) + "]", "expected an http(s) URL",
                                "Give the URL of an RFC 3161 timestamp server.");
            }
            if (c.timestamp.urls.empty() && t.has("urls")) {
                if (!t.get("urls").isArray())
                    d.error("KOMPOU0403", t.at("urls"), "expected an array of URLs", "e.g. [\"http://timestamp.example\"]");
            } else if (!t.has("urls")) {
                d.error("KOMPOU0404", t.at("urls"), "no timestamp servers are configured",
                        "Add \"urls\": [\"<RFC 3161 server>\", ...]; the next one is tried when one fails.");
            }
            c.timestamp.retries = t.integer("retries", 3, 0, 20);
            c.timestamp.retryWait = t.integer("retryWait", 10, 0, 300);
        }
    }

    if (o.has("jsign")) {
        Obj j(o.get("jsign"), "signing.json.jsign", d, {"jar", "java", "executable"});
        if (j.ok()) {
            c.jsignJar = resolvePath(c.dir, j.str("jar"));
            c.java = resolveProgram(c.dir, j.str("java"));
            c.jsignExecutable = resolveProgram(c.dir, j.str("executable"));
        }
    }
    if (o.has("signtool")) {
        Obj s(o.get("signtool"), "signing.json.signtool", d, {"path"});
        if (s.ok()) c.signtool = resolveProgram(c.dir, s.str("path"));
    }
    if (o.has("command")) {
        Obj m(o.get("command"), "signing.json.command", d, {"sign", "timestamp"});
        if (m.ok()) {
            c.commandSign = m.args("sign");
            c.commandTimestamp = m.args("timestamp");
            if (!m.has("sign")) d.error("KOMPOU0403", m.at("sign"), "'sign' is required", "Add \"sign\": [\"tool\", ..., \"{files}\"].");
            checkTemplate(c.commandSign, m.at("sign"), false, c, d);
            checkTemplate(c.commandTimestamp, m.at("timestamp"), true, c, d);
            bool signHasTs = false;
            for (auto& a : c.commandSign) signHasTs = signHasTs || a.find("{timestampUrl}") != std::string::npos;
            if (!c.timestamp.urls.empty() && !signHasTs && c.commandTimestamp.empty())
                d.error("KOMPOU0411", m.at("sign"), "the timestamp servers are not passed to the command",
                        "Use {timestampUrl} in \"sign\", or add a \"timestamp\" command that adds the timestamp afterwards.");
        }
    }
    if (c.signer == SignerType::Command && !o.has("command"))
        d.error("KOMPOU0403", "signing.json.command", "the command signer needs \"command\"",
                "Add \"command\": { \"sign\": [\"tool\", ..., \"{files}\"] }.");

    if (o.has("keystore")) {
        c.hasKeystore = true;
        auto kv = o.get("keystore");
        std::string type = kv.isObject() && kv.hasObjectMember("type") && kv["type"].isString() ? std::string(kv["type"].getString()) : "";
        auto& k = c.keystore;
        k.type = type;
        if (type == "pkcs12") {
            Obj x(kv, "signing.json.keystore", d, {"type", "file", "passwordEnv", "keyPasswordEnv", "alias"});
            if (x.ok()) {
                k.file = resolvePath(c.dir, x.str("file", true));
                k.passwordEnv = x.envName("passwordEnv", true);
                k.keyPasswordEnv = x.envName("keyPasswordEnv");
                k.alias = x.str("alias");
            }
        } else if (type == "certStore") {
            Obj x(kv, "signing.json.keystore", d, {"type", "thumbprint", "store", "machineStore"});
            if (x.ok()) {
                k.thumbprint = x.str("thumbprint", true);
                k.store = x.str("store");
                k.machineStore = x.boolean("machineStore", false);
            }
        } else if (type == "artifactSigning") {
            Obj x(kv, "signing.json.keystore", d, {"type", "endpoint", "account", "profile", "accessTokenEnv", "dlib"});
            if (x.ok()) {
                k.endpoint = x.str("endpoint", true);
                k.account = x.str("account", true);
                k.profile = x.str("profile", true);
                k.accessTokenEnv = x.envName("accessTokenEnv");
                k.dlib = resolvePath(c.dir, x.str("dlib"));
            }
        } else if (type == "esigner") {
            Obj x(kv, "signing.json.keystore", d, {"type", "credentialId", "usernameEnv", "passwordEnv", "totpSecretEnv", "endpoint"});
            if (x.ok()) {
                k.credentialId = x.str("credentialId", true);
                k.usernameEnv = x.envName("usernameEnv", true);
                k.passwordEnv = x.envName("passwordEnv", true);
                k.totpSecretEnv = x.envName("totpSecretEnv", true);
                k.endpoint = x.str("endpoint");
            }
        } else {
            d.error("KOMPOU0403", "signing.json.keystore.type",
                    type.empty() ? "the keystore has no \"type\"" : "unknown keystore type '" + type + "'",
                    "Use \"pkcs12\", \"certStore\", \"artifactSigning\" or \"esigner\".");
        }
    }

    // Which keystores each signer can use.
    if (c.signer != SignerType::Command && !apple && !gpg && !c.hasKeystore)
        d.error("KOMPOU0403", "signing.json.keystore", std::string("the ") + signerName(c.signer) + " signer needs \"keystore\"",
                "Add \"keystore\": { \"type\": \"pkcs12\", ... } (see docs/signing.md).");
    if (c.hasKeystore) {
        const auto& t = c.keystore.type;
        if (c.signer == SignerType::Jsign && t == "certStore")
            d.error("KOMPOU0403", "signing.json.keystore.type", "jsign cannot use the Windows certificate store",
                    "Use \"signer\": \"signtool\" for a certificate in the store, or a pkcs12 file with jsign.");
        if (c.signer == SignerType::Signtool && t == "esigner")
            d.error("KOMPOU0403", "signing.json.keystore.type", "signtool cannot use SSL.com eSigner",
                    "Use \"signer\": \"jsign\" for eSigner.");
        if (c.signer == SignerType::Signtool && t == "artifactSigning") {
            if (c.keystore.dlib.empty())
                d.error("KOMPOU0403", "signing.json.keystore.dlib", "signtool needs the Artifact Signing dlib",
                        "Give \"dlib\": the path of Azure.CodeSigning.Dlib.dll (from the Microsoft.ArtifactSigning.Client package).");
            if (!c.keystore.accessTokenEnv.empty())
                d.error("KOMPOU0403", "signing.json.keystore.accessTokenEnv", "signtool does not take an access token",
                        "Remove it: the dlib signs in with the Azure identity of the environment (azure/login, managed identity).");
        }
        if (c.signer == SignerType::Jsign && t == "artifactSigning" && !c.keystore.dlib.empty())
            d.error("KOMPOU0403", "signing.json.keystore.dlib", "jsign does not use the dlib", "Remove \"dlib\" (it is for signtool).");
        if (c.signer == SignerType::Command)
            d.error("KOMPOU0403", "signing.json.keystore", "the command signer does not use \"keystore\"",
                    "Remove it: the command itself knows its key (pass secrets with {env:NAME} or let the tool read them).");
        if (gpg)
            d.error("KOMPOU0403", "signing.json.keystore", "the gpg signer does not use \"keystore\"",
                    "Name the key in \"gpg\": { \"key\": \"<fingerprint>\" }; it is in the keyring of gpg.");
        if (apple)
            d.error("KOMPOU0403", "signing.json.keystore", std::string("the ") + signerName(c.signer) + " signer does not use \"keystore\"",
                    "Give the certificates in \"developerIdApplication\" (code) and \"developerIdInstaller\" (the .pkg).");
    }
    if (c.signer == SignerType::Jsign && c.jsignJar.empty() && c.jsignExecutable.empty()) {
        if (auto env = getEnvironment("KOMPOU_JSIGN_JAR"); env && !env->empty()) c.jsignJar = *env;
    }

    loadApple(o, c, d);

    if (o.has("gpg")) {
        Obj g(o.get("gpg"), "signing.json.gpg", d, {"path", "key", "homedir", "passphraseEnv"});
        if (g.ok()) {
            c.gpg.path = resolveProgram(c.dir, g.str("path"));
            c.gpg.key = g.str("key", true);
            c.gpg.homedir = resolvePath(c.dir, g.str("homedir"));
            c.gpg.passphraseEnv = g.envName("passphraseEnv");
        }
        if (!gpg)
            d.error("KOMPOU0403", "signing.json.gpg", "\"gpg\" is for \"signer\": \"gpg\"", "Remove it, or set \"signer\": \"gpg\".");
    } else if (gpg) {
        d.error("KOMPOU0403", "signing.json.gpg", "the gpg signer needs \"gpg\"", "Add \"gpg\": { \"key\": \"<fingerprint>\" }.");
    }

    c.verify = o.args("verify");
    if (!c.verify.empty()) {
        bool file = false;
        for (auto& a : c.verify) file = file || a.find("{file}") != std::string::npos;
        if (!file)
            d.error("KOMPOU0411", "signing.json.verify", "the verify command does not use {file}",
                    "Add {file} where the tool takes the file to check; it runs once per signed file.");
    }
    return d.count(Severity::Error) == before;
}

} // namespace kompou::sign
