#include "sign/Signer.h"

#include "core/Paths.h"
#include "core/Text.h"

#include <algorithm>
#include <chrono>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <set>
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
        // Masked before the quotes: a secret with a \" in it is written in another way between them.
        std::string line = quoteForDisplay(secrets_.mask(inv.exe));
        for (auto& a : inv.args) line += " " + quoteForDisplay(secrets_.mask(a));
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

    /// KOMPOU0421 when this signer cannot sign files of this kind.
    bool supports(Kind kind, Diagnostics& d) const {
        std::string why = unsupportedKind(c_, kind);
        if (why.empty()) return true;
        d.error("KOMPOU0421", "signing.json.signer", why,
                "Use a signer for this kind of file: jsign, signtool or command for Windows Installer packages; rcodesign\n"
                "(or apple on a Mac) for macOS packages; quill only for Mach-O files; gpg for .rpm packages.");
        return false;
    }

    /// Finds the program of a signer: `configured`, or `name` on PATH (KOMPOU0407, KOMPOU0408).
    bool findTool(const std::string& configured, const std::string& name, const char* where, std::string& exe, Diagnostics& d,
                  const std::string& fix) {
        exe = o_.checkTools ? findExecutable(configured.empty() ? name : configured, c_.dir) : (configured.empty() ? name : configured);
        if (exe.empty()) {
            d.error("KOMPOU0407", where, name + " was not found" + (configured.empty() ? std::string() : ": " + configured), fix);
            return false;
        }
        if (isBatchFile(exe)) {
            d.error("KOMPOU0408", where, "refusing to run " + exe + ": Windows runs .bat and .cmd files through cmd.exe",
                    "Give the path of the program itself.");
            return false;
        }
        return true;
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
        if (!supports(ctx.kind, d)) return false;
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
            if (o_.workDir.empty()) ownFolder_ = std::make_unique<PrivateFolder>("signtool");
            auto metadata = (ownFolder_ ? ownFolder_->path : fs::u8path(o_.workDir)) / "artifact-signing.json";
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
        if (!supports(ctx.kind, d)) return false;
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
    std::unique_ptr<PrivateFolder> ownFolder_;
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
        // In one pass: the names of files and the description come from the package or the staging folder, and an {env:NAME}
        // in them is text, not a variable of the job that signs.
        auto substitute = [&](const std::string& a, const std::string& file) {
            std::string r;
            for (size_t p = 0; p < a.size();) {
                size_t open = a.find('{', p), close = open == std::string::npos ? open : a.find('}', open);
                if (close == std::string::npos) return r + a.substr(p);
                r.append(a, p, open - p);
                std::string name = a.substr(open + 1, close - open - 1);
                p = close + 1;
                if (name == "file") r += file;
                else if (name == "description") r += ctx.description;
                else if (name == "url") r += ctx.url;
                else if (name == "kind") r += kindName(ctx.kind);
                else if (name == "timestampUrl") r += url;
                else if (startsWith(name, "env:")) r += getEnvironment(name.substr(4)).value_or("");
                else {
                    r += '{';
                    p = open + 1;
                }
            }
            return r;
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


// ------------------------------------------------------------------------------------------ macOS signers

/// A secret in a file that only the user can read, in a folder of its own; both are removed with the object.
class SecretFile {
public:
    SecretFile(const std::string& workDir, const std::string& name, const std::string& value) {
        std::error_code ec;
        static unsigned counter = 0;
        if (workDir.empty()) {
            dir_ = makePrivateFolder("secret");
        } else {
            dir_ = fs::u8path(workDir) / ("kompou-secret-" + std::to_string(++counter) + "-" + std::to_string(std::chrono::steady_clock::now().time_since_epoch().count()));
            fs::create_directories(dir_, ec);
        }
        fs::permissions(dir_, fs::perms::owner_all, fs::perm_options::replace, ec);
        path_ = dir_ / name;
        {
            std::ofstream f(path_, std::ios::binary);
            fs::permissions(path_, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::replace, ec);
            f << value;
            ok_ = bool(f);
        }
    }
    ~SecretFile() {
        std::error_code ec;
        if (fs::exists(path_, ec)) {
            // Overwrite before removing, so that the value does not stay in the free space of the disk as easily.
            auto size = fs::file_size(path_, ec);
            std::ofstream f(path_, std::ios::binary | std::ios::in);
            if (f && !ec) f << std::string(size_t(size), '\0');
        }
        fs::remove_all(dir_, ec);
    }
    SecretFile(const SecretFile&) = delete;
    SecretFile& operator=(const SecretFile&) = delete;
    bool ok() const { return ok_; }
    std::string path() const { return path_.u8string(); }
    std::string dir() const { return dir_.u8string(); }

private:
    fs::path dir_, path_;
    bool ok_ = false;
};

class AppleBase : public Base {
public:
    using Base::Base;
    bool adHoc() const override { return !c_.developerIdApplication.present; }

protected:
    const AppleIdentity& identity(Kind kind) const {
        return kind == Kind::Pkg ? c_.developerIdInstaller : c_.developerIdApplication;
    }
    /// The .pkg needs the installer certificate and the .dmg the application certificate: an ad hoc signature
    /// of either is of no use.
    bool pkgIdentity(Kind kind, Diagnostics& d) const {
        if (kind == Kind::Dmg && !c_.developerIdApplication.present) {
            d.error("KOMPOU0403", "signing.json.developerIdApplication", "a .dmg can only be signed with a Developer ID Application certificate",
                    "Add \"developerIdApplication\" to signing.json, or build without signing the .dmg.");
            return false;
        }
        if (kind != Kind::Pkg || c_.developerIdInstaller.present) return true;
        d.error("KOMPOU0403", "signing.json.developerIdInstaller", "a .pkg can only be signed with a Developer ID Installer certificate",
                "Add \"developerIdInstaller\" to signing.json, or build without signing the .pkg.");
        return false;
    }
    /// Runs `make(url)` once with the default server (url ""), with "none", or with each configured server in turn.
    bool withTimestamp(const std::function<std::vector<Invocation>(const std::string&)>& make, bool timestamped, Diagnostics& d) {
        if (!timestamped || c_.timestamp.none || c_.timestamp.urls.empty()) {
            for (auto& inv : make(timestamped && c_.timestamp.none ? "none" : ""))
                if (!run(inv, d)) return false;
            return true;
        }
        return withTimestampServers(make, d);
    }
    bool notarizeFailed(const std::string& file, const std::string& output, Diagnostics& d) {
        d.error("KOMPOU0422", "signing.json.notarization",
                "notarizing " + fs::u8path(file).filename().u8string() + " failed:\n" + secrets_.mask(tail(output)),
                "Read Apple's answer above; the log of the submission names the files Apple rejected (rcodesign notary-log,\n"
                "xcrun notarytool log). Apple notarizes a .pkg signed with Developer ID Installer (a .dmg: Developer ID\n"
                "Application) whose code is signed with Developer ID Application, the hardened runtime and a timestamp.");
        return false;
    }
};

/// The main executable of the bundle `dir`, or "".
std::string mainExecutable(const fs::path& dir) {
    std::error_code ec;
    std::vector<std::string> files;
    for (auto it = fs::directory_iterator(dir / "Contents" / "MacOS", ec); !ec && it != fs::directory_iterator(); it.increment(ec))
        if (it->is_regular_file(ec)) files.push_back("Contents/MacOS/" + it->path().filename().u8string());
    std::ifstream plist(dir / "Contents" / "Info.plist", std::ios::binary);
    std::string text{std::istreambuf_iterator<char>(plist), std::istreambuf_iterator<char>()};
    auto rel = bundleExecutable(text, files);
    return rel.empty() ? std::string() : (dir / fs::u8path(rel)).lexically_normal().u8string();
}

/// The Mach-O files and nested bundles and frameworks inside a bundle, deepest first. Not the main executables: they are
/// signed with their bundles, and codesign takes one for its bundle, whose other code may not be signed yet.
std::vector<std::string> insideOut(const std::string& bundle) {
    std::vector<std::pair<size_t, std::string>> found;
    std::error_code ec;
    auto root = fs::u8path(bundle);
    std::set<std::string> executables = {mainExecutable(root)};
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec)) {
        auto rel = it->path().lexically_relative(root);
        size_t depth = size_t(std::distance(rel.begin(), rel.end()));
        if (it->is_symlink(ec)) continue;  // what it points to is signed where it is
        // The version of a framework ("X.framework/Versions/A") is a bundle too.
        auto versions = it->path().parent_path();
        bool framework = versions.filename() == "Versions" && versions.parent_path().extension() == ".framework" &&
                         fs::is_regular_file(it->path() / "Resources" / "Info.plist", ec);
        if (it->is_directory(ec) && (framework || fs::is_regular_file(it->path() / "Contents" / "Info.plist", ec))) {
            found.push_back({depth, it->path().u8string()});
            // The executable of a framework has the name of the framework.
            executables.insert(framework ? (it->path() / versions.parent_path().stem()).lexically_normal().u8string() : mainExecutable(it->path()));
        } else if (it->is_regular_file(ec) && inspectMachO(it->path().u8string()).isMachO) {
            found.push_back({depth, it->path().u8string()});
        }
    }
    std::stable_sort(found.begin(), found.end(), [](auto& a, auto& b) { return a.first > b.first; });
    std::vector<std::string> out;
    for (auto& f : found)
        if (!executables.count(fs::u8path(f.second).lexically_normal().u8string())) out.push_back(f.second);
    return out;
}

class RcodesignSigner : public AppleBase {
public:
    using AppleBase::AppleBase;
    const char* name() const override { return "rcodesign"; }

    bool init(Diagnostics& d) {
        if (!findTool(c_.rcodesign, "rcodesign", "signing.json.rcodesign", exe_, d,
                      "Install rcodesign (apple-codesign 0.29.0: https://github.com/indygreg/apple-platform-rs/releases) and put it\n"
                      "on PATH, or give \"rcodesign\": { \"path\": \"...\" }."))
            return false;
        size_t errors = d.count(Severity::Error);
        for (auto* id : {&c_.developerIdApplication, &c_.developerIdInstaller}) {
            if (!id->present) continue;
            const char* where = id == &c_.developerIdApplication ? "signing.json.developerIdApplication" : "signing.json.developerIdInstaller";
            auto pw = secrets_.read(id->passwordEnv, std::string(where) + ".passwordEnv", d);
            (id == &c_.developerIdApplication ? appPassword_ : installerPassword_) = pw.value_or("");
            std::error_code ec;
            if (o_.checkTools && !fs::is_regular_file(fs::u8path(id->file), ec))
                d.error("KOMPOU0407", std::string(where) + ".file", "the .p12 file was not found: " + id->file,
                        "Check \"file\" (relative to signing.json).");
        }
        return d.count(Severity::Error) == errors;
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        if (!supports(ctx.kind, d) || !pkgIdentity(ctx.kind, d)) return false;
        const auto& id = identity(ctx.kind);
        for (auto& file : files) {
            std::unique_ptr<SecretFile> pw;
            std::vector<std::string> args = {"sign"};
            if (id.present) {
                pw = std::make_unique<SecretFile>(o_.workDir, "p12-password", ctx.kind == Kind::Pkg ? installerPassword_ : appPassword_);
                if (!pw->ok()) {
                    d.error("KOMPOU0409", "signing.json.signer", "could not write the password file for rcodesign in " + pw->dir(),
                            "Check that the temp folder can be written.");
                    return false;
                }
                args.insert(args.end(), {"--p12-file", id.file, "--p12-password-file", pw->path()});
            }
            if (ctx.kind != Kind::Pkg && ctx.kind != Kind::Dmg) {
                // The hardened runtime; --for-notarization also sets it on nested code and checks the certificate. Without it,
                // rcodesign sets it on the bundle only, and on the code in it that is named.
                if (c_.notarization.present) {
                    args.push_back("--for-notarization");
                } else {
                    args.insert(args.end(), {"--code-signature-flags", "runtime"});
                    if (ctx.kind == Kind::Bundle)
                        for (auto& inner : insideOut(file))
                            for (auto& path : rcodesignPaths(file, inner))
                                args.insert(args.end(), {"--code-signature-flags", path + ":runtime"});
                }
            }
            if (!withTimestamp(
                    [&](const std::string& url) {
                        Invocation inv{exe_, args, {}};
                        if (!url.empty()) inv.args.insert(inv.args.end(), {"--timestamp-url", url});
                        inv.args.push_back(file);
                        return std::vector<Invocation>{inv};
                    },
                    id.present, d))
                return false;
        }
        return true;
    }

    bool notarize(const std::string& file, Diagnostics& d) override {
        const auto& n = c_.notarization;
        // The API key as rcodesign reads it: a JSON file with the private key, in a folder of its own.
        SecretFile key(o_.workDir, "api-key.json", "");
        std::error_code ec;
        fs::remove(fs::u8path(key.path()), ec);  // rcodesign writes it
        std::string out;
        if (!run({exe_, {"encode-app-store-connect-api-key", "--output-path", key.path(), n.issuer, n.keyId, n.keyFile}, {}}, d, true, &out))
            return notarizeFailed(file, out, d);
        if (!run({exe_, {"notary-submit", "--api-key-file", key.path(), "--max-wait-seconds", std::to_string(n.maxWaitSeconds), "--staple", file}, {}},
                 d, true, &out))
            return notarizeFailed(file, out, d);
        return true;
    }

private:
    std::string exe_, appPassword_, installerPassword_;
};

class QuillSigner : public AppleBase {
public:
    using AppleBase::AppleBase;
    const char* name() const override { return "quill"; }

    bool init(Diagnostics& d) {
        if (!findTool(c_.quill, "quill", "signing.json.quill", exe_, d,
                      "Install quill (https://github.com/anchore/quill/releases) and put it on PATH, or give \"quill\": { \"path\": \"...\" }."))
            return false;
        const auto& id = c_.developerIdApplication;
        if (!id.present) return true;
        auto pw = secrets_.read(id.passwordEnv, "signing.json.developerIdApplication.passwordEnv", d);
        if (!pw) return false;
        env_ = {{"QUILL_SIGN_P12", id.file}, {"QUILL_SIGN_PASSWORD", *pw}};
        return true;
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        if (!supports(ctx.kind, d)) return false;
        for (auto& file : files) {
            Invocation inv{exe_, {"sign"}, env_};
            if (env_.empty()) inv.args.push_back("--ad-hoc");
            inv.args.push_back(file);
            if (!run(inv, d)) return false;
        }
        return true;
    }

private:
    std::string exe_;
    EnvironmentOverrides env_;
};

class AppleSigner : public AppleBase {
public:
    using AppleBase::AppleBase;
    const char* name() const override { return "apple"; }

    bool init(Diagnostics& d) {
#ifndef __APPLE__
        if (o_.checkTools) {
            d.error("KOMPOU0407", "signing.json.signer", "the apple signer (codesign, productsign, notarytool) runs on macOS only",
                    "Use \"signer\": \"rcodesign\" on Windows and Linux.");
            return false;
        }
#endif
        const std::string fix = "Install Xcode or its Command Line Tools (xcode-select --install).";
        return findTool({}, "codesign", "signing.json.signer", codesign_, d, fix) &&
               findTool({}, "productsign", "signing.json.signer", productsign_, d, fix) && findTool({}, "xcrun", "signing.json.signer", xcrun_, d, fix);
    }

    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics& d) override {
        if (!supports(ctx.kind, d) || !pkgIdentity(ctx.kind, d)) return false;
        const auto& id = identity(ctx.kind);
        if (ctx.kind == Kind::Pkg) {
            for (auto& file : files) {
                std::string signedCopy = file + ".signed";
                std::vector<std::string> args = {"--sign", id.identity};
                if (!id.keychain.empty()) args.insert(args.end(), {"--keychain", id.keychain});
                if (!withTimestamp(
                        [&](const std::string& url) {
                            Invocation inv{productsign_, args, {}};
                            if (url != "none") inv.args.push_back("--timestamp");
                            inv.args.insert(inv.args.end(), {file, signedCopy});
                            return std::vector<Invocation>{inv};
                        },
                        true, d))
                    return false;
                std::error_code ec;
                fs::rename(fs::u8path(signedCopy), fs::u8path(file), ec);
                if (ec) {
                    d.error("KOMPOU0409", "signing.json.signer", "could not replace " + file + " by its signed copy: " + ec.message(),
                            "Check the output folder.");
                    return false;
                }
            }
            return true;
        }
        if (ctx.kind == Kind::Dmg) {
            // A disk image has no hardened runtime and nothing inside to sign first.
            std::vector<std::string> args = {"--force", "--sign", id.identity};
            if (!id.keychain.empty()) args.insert(args.end(), {"--keychain", id.keychain});
            for (auto& file : files)
                if (!withTimestamp(
                        [&](const std::string& url) {
                            Invocation inv{codesign_, args, {}};
                            inv.args.push_back(url == "none" ? "--timestamp=none" : url.empty() ? "--timestamp" : "--timestamp=" + url);
                            inv.args.push_back(file);
                            return std::vector<Invocation>{inv};
                        },
                        true, d))
                    return false;
            return true;
        }
        // Code: each bundle from the inside out (its Mach-O files and nested bundles first), deepest first.
        std::vector<std::string> paths;
        for (auto& file : files) {
            if (ctx.kind == Kind::Bundle)
                for (auto& inner : insideOut(file)) paths.push_back(inner);
            paths.push_back(file);
        }
        // The entitlements of an earlier signature stay, as with rcodesign; code without any is signed the same way.
        std::vector<std::string> args = {"--force", "--sign", id.present ? id.identity : "-", "--options", "runtime", "--preserve-metadata=entitlements"};
        if (id.present && !id.keychain.empty()) args.insert(args.end(), {"--keychain", id.keychain});
        for (auto& path : paths)
            if (!withTimestamp(
                    [&](const std::string& url) {
                        Invocation inv{codesign_, args, {}};
                        if (id.present) inv.args.push_back(url == "none" ? "--timestamp=none" : url.empty() ? "--timestamp" : "--timestamp=" + url);
                        inv.args.push_back(path);
                        return std::vector<Invocation>{inv};
                    },
                    id.present, d))
                return false;
        return true;
    }

    bool notarize(const std::string& file, Diagnostics& d) override {
        const auto& n = c_.notarization;
        std::vector<std::string> args = {"notarytool", "submit", file, "--wait", "--timeout", std::to_string(n.maxWaitSeconds) + "s"};
        if (!n.keychainProfile.empty()) args.insert(args.end(), {"--keychain-profile", n.keychainProfile});
        else args.insert(args.end(), {"--key", n.keyFile, "--key-id", n.keyId, "--issuer", n.issuer});
        std::string out;
        // notarytool ends with 0 when the submission was processed, also when Apple rejected it: read the status.
        if (!run({xcrun_, args, {}}, d, true, &out) || out.find("status: Accepted") == std::string::npos) return notarizeFailed(file, out, d);
        if (!run({xcrun_, {"stapler", "staple", file}, {}}, d, true, &out)) return notarizeFailed(file, out, d);
        return true;
    }

private:
    std::string codesign_, productsign_, xcrun_;
};

// ------------------------------------------------------------------------------------------------ gpg

class GpgSigner : public Base {
public:
    using Base::Base;
    const char* name() const override { return "gpg"; }

    bool init(Diagnostics& d) {
        if (!findTool(c_.gpg.path, "gpg", "signing.json.gpg.path", exe_, d,
                      "Install GnuPG 2.2 or later (Windows: Gpg4win) and put gpg on PATH, or give \"gpg\": { \"path\": \"...\" }."))
            return false;
        std::error_code ec;
        if (o_.checkTools && !c_.gpg.homedir.empty() && !fs::is_directory(fs::u8path(c_.gpg.homedir), ec)) {
            d.error("KOMPOU0407", "signing.json.gpg.homedir", "the folder of the keyring was not found: " + c_.gpg.homedir,
                    "Check \"homedir\" (relative to signing.json), or leave it out for the keyring of this user.");
            return false;
        }
        if (c_.gpg.passphraseEnv.empty()) return true;
        auto passphrase = secrets_.read(c_.gpg.passphraseEnv, "signing.json.gpg.passphraseEnv", d);
        passphrase_ = passphrase.value_or("");
        return passphrase.has_value();
    }

    /// Only says why it cannot (KOMPOU0421): an .rpm gets a detached signature of its header (sign/RpmPackage.h).
    bool sign(const std::vector<std::string>&, const SignContext& ctx, Diagnostics& d) override {
        supports(ctx.kind, d);
        return false;
    }

    bool signDetached(const std::string& file, const std::string& signature, Diagnostics& d) override {
        // --batch: a question of gpg itself fails instead of waiting. gpg-agent still asks for a passphrase that it does not have.
        std::vector<std::string> args = {"--batch", "--yes", "--no-armor"};
        if (!c_.gpg.homedir.empty()) args.insert(args.end(), {"--homedir", c_.gpg.homedir});
        std::unique_ptr<SecretFile> passphrase;
        if (!c_.gpg.passphraseEnv.empty()) {
            passphrase = std::make_unique<SecretFile>(o_.workDir, "passphrase", passphrase_);
            if (!passphrase->ok()) {
                d.error("KOMPOU0409", "signing.json.signer", "could not write the passphrase file for gpg in " + passphrase->dir(),
                        "Check that the temp folder can be written.");
                return false;
            }
            args.insert(args.end(), {"--pinentry-mode", "loopback", "--passphrase-file", passphrase->path()});
        }
        args.insert(args.end(), {"--local-user", c_.gpg.key, "--output", signature, "--detach-sign", file});
        return run({exe_, args, {}}, d);
    }

private:
    std::string exe_, passphrase_;
};

} // namespace

bool Signer::notarize(const std::string&, Diagnostics& d) {
    d.error("KOMPOU0421", "signing.json.notarization", std::string(name()) + " does not notarize",
            "Notarize with \"signer\": \"rcodesign\" or \"apple\".");
    return false;
}

bool Signer::signDetached(const std::string&, const std::string&, Diagnostics& d) {
    d.error("KOMPOU0421", "signing.json.signer", std::string(name()) + " does not make detached signatures", "Use \"signer\": \"gpg\".");
    return false;
}

std::string unsupportedKind(const Config& c, Kind kind) {
    if (c.signer == SignerType::Gpg)
        return kind == Kind::Rpm ? std::string() : std::string("gpg signs .rpm packages; it cannot sign files of Windows or macOS (") + kindName(kind) + ")";
    if (kind == Kind::Rpm && c.signer != SignerType::Command) return std::string(signerName(c.signer)) + " cannot sign an .rpm package";
    bool appleKind = isAppleKind(kind);
    switch (c.signer) {
    case SignerType::Jsign:
    case SignerType::Signtool:
        return appleKind ? std::string(signerName(c.signer)) + " signs Windows files; it cannot sign macOS code or packages (" +
                               kindName(kind) + ")"
                         : std::string();
    case SignerType::Command: return {};
    case SignerType::Quill:
        if (kind == Kind::Bundle || kind == Kind::Pkg || kind == Kind::Dmg)
            return std::string("quill signs Mach-O files only, not ") +
                   (kind == Kind::Bundle ? "bundles" : kind == Kind::Pkg ? "installer packages" : "disk images");
        [[fallthrough]];
    default:
        return appleKind ? std::string() : std::string(signerName(c.signer)) + " signs macOS code and packages; it cannot sign " + kindName(kind) +
                                               " files of Windows";
    }
}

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

std::vector<std::string> rcodesignPaths(const std::string& bundle, const std::string& inner, char separator) {
    // The folders that rcodesign (apple-bundles, nested_bundles) takes for bundles. It does not look at Contents, nor at the
    // Resources of a framework.
    auto isBundle = [](const fs::path& dir) {
        std::error_code ec;
        if (dir.filename() == "Contents" || (dir.filename() == "Resources" && dir.parent_path().filename() != "Contents")) return false;
        for (auto plist : {"Contents/Info.plist", "Info.plist", "Resources/Info.plist"})
            if (fs::is_regular_file(dir / plist, ec)) return true;
        return false;
    };
    auto dir = fs::u8path(bundle);
    std::string plain, joined;
    const auto rel = fs::u8path(inner).lexically_relative(dir);
    for (const auto& part : rel) {
        if (!plain.empty()) {
            plain += separator;
            joined += isBundle(dir) ? '/' : separator;
        }
        plain += part.u8string();
        joined += part.u8string();
        dir /= part;
    }
    if (plain == joined) return {plain};
    return {plain, joined};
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
    case SignerType::Rcodesign: {
        auto s = std::make_unique<RcodesignSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    case SignerType::Quill: {
        auto s = std::make_unique<QuillSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    case SignerType::Apple: {
        auto s = std::make_unique<AppleSigner>(config, secrets, options);
        if (!s->init(d)) return nullptr;
        return s;
    }
    case SignerType::Gpg: {
        auto s = std::make_unique<GpgSigner>(config, secrets, options);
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
