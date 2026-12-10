#include "sign/Signer.h"

#include "core/Text.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <thread>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

#ifdef _WIN32
constexpr bool kWindows = true;
#else
constexpr bool kWindows = false;
#endif

ProcessResult defaultRunner(const Invocation& i) {
    return i.env.empty() ? runProcess(i.exe, i.args) : runProcess(i.exe, i.args, i.env);
}

std::string quoteForDisplay(const std::string& a) {
    if (!a.empty() && a.find_first_of(" \t\"") == std::string::npos) return a;
    return "\"" + replaceAll(a, "\"", "\\\"") + "\"";
}

/// The last lines of a tool's output, for an error message.
std::string tail(const std::string& output) {
    std::string t = output;
    while (!t.empty() && (t.back() == '\n' || t.back() == '\r' || t.back() == ' ')) t.pop_back();
    if (t.size() > 2000) t = "...\n" + t.substr(t.size() - 2000);
    return t;
}

class Base : public Signer {
public:
    Base(const Config& c, Secrets& s, SignerOptions o) : c_(c), secrets_(s), o_(std::move(o)) {
        if (!o_.runner) o_.runner = defaultRunner;
        if (!o_.log) o_.log = [](const std::string&) {};
        if (!o_.sleep) o_.sleep = [](int seconds) { std::this_thread::sleep_for(std::chrono::seconds(seconds)); };
    }

protected:
    std::string show(const Invocation& inv) const {
        std::string line = quoteForDisplay(inv.exe);
        for (auto& a : inv.args) line += " " + quoteForDisplay(a);
        return secrets_.mask(line);
    }

    /// Runs one invocation. A failure is reported as KOMPOU0409 unless `quiet`.
    bool run(const Invocation& inv, Diagnostics& d, bool quiet = false, std::string* output = nullptr) {
        o_.log("  " + show(inv));
        ProcessResult r;
        try {
            r = o_.runner(inv);
        } catch (const FatalError& e) {
            d.error("KOMPOU0407", "signing.json.signer", secrets_.mask(e.diag.message),
                    "Check that the signing tool exists and can run on this machine.");
            return false;
        }
        if (output) *output = secrets_.mask(r.output);
        if (r.exitCode != 0 && !quiet)
            d.error("KOMPOU0409", "signing.json.signer",
                    std::string(name()) + " failed (exit code " + std::to_string(r.exitCode) + "):\n" + secrets_.mask(tail(r.output)),
                    "Read the tool's message above. Check the key settings in signing.json and that the secrets are set\n"
                    "in the environment; run with the same signing.json and --dry-run to see the files.");
        return r.exitCode == 0;
    }

    /// Tries each timestamp server `retries + 1` times until `make(url)` succeeds (KOMPOU0410).
    bool withTimestampServers(const std::function<std::vector<Invocation>(const std::string&)>& make, Diagnostics& d) {
        std::string last;
        for (auto& url : c_.timestamp.urls) {
            for (int attempt = 0; attempt <= c_.timestamp.retries; ++attempt) {
                if (attempt > 0 && c_.timestamp.retryWait > 0) o_.sleep(c_.timestamp.retryWait);
                bool ok = true;
                for (auto& inv : make(url)) {
                    std::string out;
                    if (!run(inv, d, true, &out)) {
                        ok = false;
                        last = tail(out);
                        break;
                    }
                }
                if (ok) return true;
                o_.log("  timestamp server " + url + " failed (attempt " + std::to_string(attempt + 1) + ")");
            }
        }
        d.error("KOMPOU0410", "signing.json.timestamp",
                "adding the timestamp failed with every server (" + join(c_.timestamp.urls, ", ") + "):\n" + last,
                "Check the network and the server URLs; add another RFC 3161 server to \"urls\", or raise \"retries\".");
        return false;
    }

    const Config& c_;
    Secrets& secrets_;
    SignerOptions o_;
};

// ---------------------------------------------------------------------------------------------- jsign

class JsignSigner : public Base {
public:
    JsignSigner(const Config& c, Secrets& s, SignerOptions o) : Base(c, s, std::move(o)) {}
    const char* name() const override { return "jsign"; }

    bool init(Diagnostics& d) {
        if (!c_.jsignExecutable.empty()) {
            exe_ = o_.checkTools ? findExecutable(c_.jsignExecutable, c_.dir) : c_.jsignExecutable;
            if (exe_.empty()) {
                d.error("KOMPOU0407", "signing.json.jsign.executable", "jsign was not found: " + c_.jsignExecutable,
                        "Give the path of the jsign executable, or \"jar\" (java -jar jsign.jar).");
                return false;
            }
        } else {
            std::error_code ec;
            if (c_.jsignJar.empty() || (o_.checkTools && !fs::is_regular_file(fs::u8path(c_.jsignJar), ec))) {
                d.error("KOMPOU0407", "signing.json.jsign.jar",
                        c_.jsignJar.empty() ? "the jsign jar is not configured" : "the jsign jar was not found: " + c_.jsignJar,
                        "Download jsign-<version>.jar (https://github.com/ebourg/jsign/releases or Maven Central net.jsign:jsign)\n"
                        "and give its path in \"jsign\": { \"jar\": \"...\" }, or set KOMPOU_JSIGN_JAR.");
                return false;
            }
            std::string java = c_.java;
            if (java.empty()) {
                if (auto home = getEnvironment("JAVA_HOME"); home && !home->empty())
                    java = (fs::u8path(*home) / "bin" / (kWindows ? "java.exe" : "java")).u8string();
                std::error_code ec2;
                if (java.empty() || !fs::is_regular_file(fs::u8path(java), ec2)) java = "java";
            }
            exe_ = o_.checkTools ? findExecutable(java, c_.dir) : java;
            if (exe_.empty()) {
                d.error("KOMPOU0407", "signing.json.jsign.java", "Java was not found (jsign runs on Java 8 or later)",
                        "Install a Java runtime, set JAVA_HOME, or give \"jsign\": { \"java\": \"<path of java>\" }.");
                return false;
            }
            prefix_ = {"-jar", c_.jsignJar};
        }
        if (isBatchFile(exe_)) {
            d.error("KOMPOU0408", "signing.json.jsign", "refusing to run " + exe_ + ": Windows runs .bat and .cmd files through cmd.exe",
                    "Use \"jar\" (java -jar jsign.jar) instead of the jsign.cmd wrapper.");
            return false;
        }
        return keystore(d);
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        std::vector<std::string> args = prefix_;
        args.insert(args.end(), store_.begin(), store_.end());
        args.insert(args.end(), {"--alg", "SHA-256"});
        if (!ctx.description.empty()) args.insert(args.end(), {"--name", ctx.description});
        if (!ctx.url.empty()) args.insert(args.end(), {"--url", ctx.url});
        if (!c_.timestamp.none && !c_.timestamp.urls.empty())
            args.insert(args.end(), {"--tsaurl", join(c_.timestamp.urls, ","), "--tsmode", "RFC3161", "--tsretries",
                                     std::to_string(c_.timestamp.retries), "--tsretrywait", std::to_string(c_.timestamp.retryWait)});
        // jsign adds a nested signature by default; --replace replaces the existing ones.
        if (ctx.replace) args.push_back("--replace");
        size_t fixed = exe_.size();
        for (auto& a : args) fixed += a.size() + 3;
        for (auto& batch : batches(files, fixed)) {
            Invocation inv{exe_, args, env_};
            inv.args.insert(inv.args.end(), batch.begin(), batch.end());
            if (!run(inv, d)) return false;
        }
        return true;
    }

private:
    bool keystore(Diagnostics& d) {
        const auto& k = c_.keystore;
        size_t errors = d.count(Severity::Error);
        if (k.type == "pkcs12") {
            secrets_.read(k.passwordEnv, "signing.json.keystore.passwordEnv", d);
            store_ = {"--storetype", "PKCS12", "--keystore", k.file, "--storepass", "env:" + k.passwordEnv};
            if (!k.keyPasswordEnv.empty()) {
                secrets_.read(k.keyPasswordEnv, "signing.json.keystore.keyPasswordEnv", d);
                store_.insert(store_.end(), {"--keypass", "env:" + k.keyPasswordEnv});
            }
            if (!k.alias.empty()) store_.insert(store_.end(), {"--alias", k.alias});
            std::error_code ec;
            if (o_.checkTools && !fs::is_regular_file(fs::u8path(k.file), ec))
                d.error("KOMPOU0407", "signing.json.keystore.file", "the PKCS#12 file was not found: " + k.file,
                        "Check \"file\" (relative to signing.json).");
        } else if (k.type == "artifactSigning") {
            // TRUSTEDSIGNING: the endpoint, account/profile, and an access token (or AZURE_* variables read by jsign).
            store_ = {"--storetype", "TRUSTEDSIGNING", "--keystore", k.endpoint, "--alias", k.account + "/" + k.profile};
            if (!k.accessTokenEnv.empty()) {
                secrets_.read(k.accessTokenEnv, "signing.json.keystore.accessTokenEnv", d);
                store_.insert(store_.end(), {"--storepass", "env:" + k.accessTokenEnv});
            }
        } else if (k.type == "esigner") {
            // ESIGNER: --storepass "<username>|<password>", --keypass <TOTP secret>. The combined value goes into
            // a variable of the child's environment only, so that it is not on the command line either.
            auto user = secrets_.read(k.usernameEnv, "signing.json.keystore.usernameEnv", d);
            auto pass = secrets_.read(k.passwordEnv, "signing.json.keystore.passwordEnv", d);
            secrets_.read(k.totpSecretEnv, "signing.json.keystore.totpSecretEnv", d);
            if (user && pass) {
                secrets_.add(*user + "|" + *pass);
                env_.push_back({"KOMPOU_JSIGN_STOREPASS", *user + "|" + *pass});
            }
            store_ = {"--storetype", "ESIGNER", "--storepass", "env:KOMPOU_JSIGN_STOREPASS", "--keypass", "env:" + k.totpSecretEnv,
                      "--alias", k.credentialId};
            if (!k.endpoint.empty()) store_.insert(store_.end(), {"--keystore", k.endpoint});
        }
        return d.count(Severity::Error) == errors;
    }

    std::string exe_;
    std::vector<std::string> prefix_, store_;
    EnvironmentOverrides env_;
};

// ------------------------------------------------------------------------------------------- signtool

std::string findSigntool() {
    if (auto p = findExecutable("signtool.exe", {}); !p.empty()) return p;
    auto root = getEnvironment("ProgramFiles(x86)");
    if (!root) return {};
    auto bin = fs::u8path(*root) / "Windows Kits" / "10" / "bin";
    std::error_code ec;
    std::vector<fs::path> versions;
    for (auto& e : fs::directory_iterator(bin, ec))
        if (e.is_directory(ec) && startsWith(e.path().filename().u8string(), "10.")) versions.push_back(e.path());
    // Newest first: compare the version numbers, not the text.
    std::sort(versions.begin(), versions.end(), [](const fs::path& a, const fs::path& b) {
        auto pa = split(a.filename().u8string(), '.'), pb = split(b.filename().u8string(), '.');
        for (size_t i = 0; i < std::min(pa.size(), pb.size()); ++i)
            if (pa[i] != pb[i]) return std::atoi(pa[i].c_str()) > std::atoi(pb[i].c_str());
        return pa.size() > pb.size();
    });
    versions.push_back(bin);
    for (auto& v : versions)
        if (fs::is_regular_file(v / "x64" / "signtool.exe", ec)) return (v / "x64" / "signtool.exe").u8string();
    return {};
}

class SigntoolSigner : public Base {
public:
    SigntoolSigner(const Config& c, Secrets& s, SignerOptions o) : Base(c, s, std::move(o)) {}
    const char* name() const override { return "signtool"; }

    bool init(Diagnostics& d) {
        if (!o_.checkTools) {
            exe_ = c_.signtool.empty() ? "signtool.exe" : c_.signtool;
        } else {
            if (!kWindows) {
                d.error("KOMPOU0407", "signing.json.signer", "signtool runs on Windows only",
                        "Use \"signer\": \"jsign\" on macOS and Linux.");
                return false;
            }
            exe_ = c_.signtool.empty() ? findSigntool() : findExecutable(c_.signtool, c_.dir);
            if (exe_.empty()) {
                d.error("KOMPOU0407", "signing.json.signtool",
                        "signtool.exe was not found" + (c_.signtool.empty() ? std::string() : ": " + c_.signtool),
                        "Install the Windows SDK (Signing Tools), or give \"signtool\": { \"path\": \"...\" }.");
                return false;
            }
        }
        if (isBatchFile(exe_)) {
            d.error("KOMPOU0408", "signing.json.signtool", "refusing to run " + exe_ + ": Windows runs .bat and .cmd files through cmd.exe",
                    "Give the path of signtool.exe.");
            return false;
        }
        const auto& k = c_.keystore;
        size_t errors = d.count(Severity::Error);
        if (k.type == "pkcs12") {
            auto pw = secrets_.read(k.passwordEnv, "signing.json.keystore.passwordEnv", d);
            store_ = {"/f", k.file};
            if (pw) store_.insert(store_.end(), {"/p", *pw});
            d.warning("KOMPOU0425", "signing.json.keystore",
                      "signtool takes the PFX password on its command line, where other processes of this user can read it",
                      "Prefer \"signer\": \"jsign\" (it reads the password from the environment), or import the certificate\n"
                      "and use \"type\": \"certStore\". Kompou masks the password in its own output.");
        } else if (k.type == "certStore") {
            store_ = {"/sha1", k.thumbprint};
            if (!k.store.empty()) store_.insert(store_.end(), {"/s", k.store});
            if (k.machineStore) store_.push_back("/sm");
        } else if (k.type == "artifactSigning") {
            // The dlib reads the account from a metadata file and signs in with the environment's Azure identity.
            auto metadata = fs::u8path(o_.workDir.empty() ? fs::temp_directory_path().u8string() : o_.workDir) / "artifact-signing.json";
            std::string endpoint = k.endpoint.find("://") == std::string::npos ? "https://" + k.endpoint : k.endpoint;
            std::ofstream f(metadata, std::ios::binary);
            f << "{\n  \"Endpoint\": " << jsonQuote(endpoint) << ",\n  \"CodeSigningAccountName\": " << jsonQuote(k.account)
              << ",\n  \"CertificateProfileName\": " << jsonQuote(k.profile) << "\n}\n";
            store_ = {"/dlib", k.dlib, "/dmdf", metadata.u8string()};
            std::error_code ec;
            if (o_.checkTools && !fs::is_regular_file(fs::u8path(k.dlib), ec))
                d.error("KOMPOU0407", "signing.json.keystore.dlib", "the Artifact Signing dlib was not found: " + k.dlib,
                        "Give the path of Azure.CodeSigning.Dlib.dll for the CPU of signtool.exe.");
        }
        return d.count(Severity::Error) == errors;
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        std::vector<std::string> args = {"sign", "/fd", "SHA256"};
        if (!ctx.description.empty()) args.insert(args.end(), {"/d", ctx.description});
        if (!ctx.url.empty()) args.insert(args.end(), {"/du", ctx.url});
        // signtool replaces the primary signature by default; /as appends one.
        if (ctx.append) args.push_back("/as");
        args.insert(args.end(), store_.begin(), store_.end());
        bool timestamp = !c_.timestamp.none && !c_.timestamp.urls.empty();
        size_t fixed = exe_.size() + 64;
        for (auto& a : args) fixed += a.size() + 3;
        for (auto& batch : batches(files, fixed)) {
            if (timestamp && ctx.append) {
                // An appended signature is timestamped while signing (signtool timestamp addresses the primary one).
                if (!withTimestampServers(
                        [&](const std::string& url) {
                            Invocation inv{exe_, args, {}};
                            inv.args.insert(inv.args.end(), {"/tr", url, "/td", "SHA256"});
                            inv.args.insert(inv.args.end(), batch.begin(), batch.end());
                            return std::vector<Invocation>{inv};
                        },
                        d))
                    return false;
                continue;
            }
            Invocation inv{exe_, args, {}};
            inv.args.insert(inv.args.end(), batch.begin(), batch.end());
            if (!run(inv, d)) return false;
            if (timestamp &&
                !withTimestampServers(
                    [&](const std::string& url) {
                        Invocation ts{exe_, {"timestamp", "/tr", url, "/td", "SHA256"}, {}};
                        ts.args.insert(ts.args.end(), batch.begin(), batch.end());
                        return std::vector<Invocation>{ts};
                    },
                    d))
                return false;
        }
        return true;
    }

private:
    std::string exe_;
    std::vector<std::string> store_;
};

// -------------------------------------------------------------------------------------------- command

class CommandSigner : public Base {
public:
    CommandSigner(const Config& c, Secrets& s, SignerOptions o) : Base(c, s, std::move(o)) {}
    const char* name() const override { return "command"; }

    bool init(Diagnostics& d) {
        size_t errors = d.count(Severity::Error);
        for (auto* t : {&c_.commandSign, &c_.commandTimestamp}) {
            if (t->empty()) continue;
            std::string exe = o_.checkTools ? findExecutable((*t)[0], c_.dir) : (*t)[0];
            if (exe.empty()) {
                d.error("KOMPOU0407", "signing.json.command", "the program " + (*t)[0] + " was not found",
                        "Give its path (relative to signing.json) or put it on PATH.");
                continue;
            }
            if (isBatchFile(exe)) {
                d.error("KOMPOU0408", "signing.json.command", "refusing to run " + exe + ": Windows runs .bat and .cmd files through cmd.exe",
                        "Run the program itself, or a PowerShell script through powershell.exe -File (arguments stay separate).");
                continue;
            }
            (t == &c_.commandSign ? signExe_ : timestampExe_) = exe;
            // {env:NAME}: read now, so that a missing variable stops before anything is signed.
            for (auto& a : *t)
                for (size_t p = a.find("{env:"); p != std::string::npos; p = a.find("{env:", p + 1)) {
                    size_t e = a.find('}', p);
                    if (e != std::string::npos) secrets_.read(a.substr(p + 5, e - p - 5), "signing.json.command", d);
                }
        }
        return d.count(Severity::Error) == errors;
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        bool tsInSign = false;
        for (auto& a : c_.commandSign) tsInSign = tsInSign || a.find("{timestampUrl}") != std::string::npos;
        bool timestamp = !c_.timestamp.none && !c_.timestamp.urls.empty();
        size_t fixed = 64;
        for (auto& a : c_.commandSign) fixed += a.size() + 3;
        for (auto& batch : batches(files, fixed)) {
            if (tsInSign && timestamp) {
                if (!withTimestampServers([&](const std::string& url) { return expand(signExe_, c_.commandSign, batch, ctx, url); }, d))
                    return false;
            } else {
                for (auto& inv : expand(signExe_, c_.commandSign, batch, ctx, {}))
                    if (!run(inv, d)) return false;
            }
            if (!tsInSign && timestamp && !c_.commandTimestamp.empty() &&
                !withTimestampServers([&](const std::string& url) { return expand(timestampExe_, c_.commandTimestamp, batch, ctx, url); }, d))
                return false;
        }
        return true;
    }

    /// The runs of a template for these files: one with {files}, one per file with {file}.
    std::vector<Invocation> expand(const std::string& exe, const std::vector<std::string>& tmpl, const std::vector<std::string>& files,
                                   const SignContext& ctx, const std::string& url) const {
        bool perFile = false;
        for (auto& a : tmpl) perFile = perFile || a.find("{file}") != std::string::npos;
        auto substitute = [&](std::string a, const std::string& file) {
            a = replaceAll(a, "{file}", file);
            a = replaceAll(a, "{description}", ctx.description);
            a = replaceAll(a, "{url}", ctx.url);
            a = replaceAll(a, "{kind}", kindName(ctx.kind));
            a = replaceAll(a, "{timestampUrl}", url);
            for (size_t p = a.find("{env:"); p != std::string::npos; p = a.find("{env:")) {
                size_t e = a.find('}', p);
                if (e == std::string::npos) break;
                a.replace(p, e - p + 1, getEnvironment(a.substr(p + 5, e - p - 5)).value_or(""));
            }
            return a;
        };
        std::vector<Invocation> out;
        auto one = [&](const std::string& file) {
            Invocation inv{exe, {}, {}};
            for (size_t i = 1; i < tmpl.size(); ++i) {
                if (tmpl[i] == "{files}") inv.args.insert(inv.args.end(), files.begin(), files.end());
                else inv.args.push_back(substitute(tmpl[i], file));
            }
            out.push_back(std::move(inv));
        };
        if (perFile)
            for (auto& f : files) one(f);
        else
            one({});
        return out;
    }

private:
    std::string signExe_, timestampExe_;
};

} // namespace

bool isBatchFile(const std::string& path) {
    std::string ext = toLowerAscii(fs::u8path(path).extension().u8string());
    return ext == ".bat" || ext == ".cmd";
}

std::string findExecutable(const std::string& nameOrPath, const std::string& baseDir) {
    if (nameOrPath.empty()) return {};
    auto p = fs::u8path(nameOrPath);
    std::error_code ec;
    bool isPath = nameOrPath.find('/') != std::string::npos || nameOrPath.find('\\') != std::string::npos || p.is_absolute();
    if (isPath) {
        auto full = p.is_absolute() || baseDir.empty() ? p : fs::u8path(baseDir) / p;
        if (fs::is_regular_file(full, ec)) return full.lexically_normal().u8string();
        if (kWindows && !full.has_extension() && fs::is_regular_file(fs::path(full).concat(".exe"), ec))
            return fs::path(full).concat(".exe").lexically_normal().u8string();
        return {};
    }
    std::string found = findOnPath(nameOrPath);
    if (found.empty() && kWindows && !p.has_extension()) found = findOnPath(nameOrPath + ".exe");
    return found;
}

std::vector<std::vector<std::string>> batches(const std::vector<std::string>& files, size_t fixedLength) {
    constexpr size_t limit = 30000;
    std::vector<std::vector<std::string>> out;
    size_t length = fixedLength;
    for (auto& f : files) {
        if (out.empty() || (length + f.size() + 3 > limit && !out.back().empty())) {
            out.emplace_back();
            length = fixedLength;
        }
        out.back().push_back(f);
        length += f.size() + 3;
    }
    return out;
}

std::unique_ptr<Signer> makeSigner(const Config& config, Secrets& secrets, const SignerOptions& options, Diagnostics& d) {
    switch (config.signer) {
    case SignerType::Jsign: {
        auto s = std::make_unique<JsignSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    case SignerType::Signtool: {
        auto s = std::make_unique<SigntoolSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    default: {
        auto s = std::make_unique<CommandSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    }
}

} // namespace kompou::sign
