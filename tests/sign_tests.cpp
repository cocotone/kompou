// Unit tests of code signing (src/sign): what is signed and why (PE headers, script signature blocks,
// include/exclude, duplicates), signing.json, the arguments and environment each signing tool gets
// (with a recording runner instead of the real tools: nothing connects to a signing service), the
// masking of secrets, and the staging folder. Real processes are this executable started again with
// --print-env, --exit or --fake-sign, so no signing tool is needed.
//
//   kompou_sign_tests <work dir>
#include "core/Process.h"
#include "core/Text.h"
#include "ir/Model.h"
#include "msi/Tables.h"
#include "sign/Config.h"
#include "sign/Detect.h"
#include "sign/Glob.h"
#include "sign/Package.h"
#include "sign/Plan.h"
#include "sign/Secrets.h"
#include "sign/Sha256.h"
#include "sign/Signer.h"
#include "sign/Stage.h"

#include <algorithm>
#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#ifdef _WIN32
#include <windows.h>
#endif

namespace fs = std::filesystem;
using namespace kompou;
using namespace kompou::sign;

namespace {

int g_failures = 0;
int g_checks = 0;
fs::path g_work;
std::string g_self;

#define CHECK(cond)                                                                     \
    do {                                                                                \
        ++g_checks;                                                                     \
        if (!(cond)) {                                                                  \
            ++g_failures;                                                               \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                               \
    } while (0)

#define CHECK_EQ(a, b)                                                                  \
    do {                                                                                \
        ++g_checks;                                                                     \
        auto va = (a);                                                                  \
        auto vb = (b);                                                                  \
        if (!(va == vb)) {                                                              \
            ++g_failures;                                                               \
            std::fprintf(stderr, "%s(%d): CHECK_EQ failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                               \
    } while (0)

// ---- helpers

bool hasCode(const Diagnostics& d, const std::string& code) {
    for (auto& x : d.items)
        if (x.code == code) return true;
    return false;
}

void dump(const Diagnostics& d) {
    for (auto& x : d.items) std::fprintf(stderr, "    %s %s: %s\n", x.code.c_str(), x.where.c_str(), x.message.c_str());
}

std::string write(const fs::path& p, const std::string& bytes) {
    fs::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
    return p.u8string();
}

std::string read(const std::string& p) {
    std::ifstream f(fs::u8path(p), std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

// DER
std::string tlv(uint8_t tag, const std::string& content) {
    std::string out(1, char(tag));
    size_t n = content.size();
    if (n < 0x80) out += char(n);
    else if (n < 0x100) out += "\x81" + std::string(1, char(n));
    else out += "\x82" + std::string(1, char(n >> 8)) + std::string(1, char(n & 0xFF));
    return out + content;
}
std::string seq(const std::string& c) { return tlv(0x30, c); }
std::string name(const std::string& cn) { return seq(tlv(0x31, seq(tlv(0x06, "\x55\x04\x03") + tlv(0x0C, cn)))); }
std::string integer(int v) { return tlv(0x02, std::string(1, char(v))); }
const std::string kSignedData = tlv(0x06, "\x2A\x86\x48\x86\xF7\x0D\x01\x07\x02");
const std::string kData = tlv(0x06, "\x2A\x86\x48\x86\xF7\x0D\x01\x07\x01");

std::string certificate(int serial, const std::string& issuer, const std::string& subject) {
    std::string tbs = seq(tlv(0xA0, integer(2)) + integer(serial) + seq("") + name(issuer) + seq("") + name(subject));
    return seq(tbs + seq("") + tlv(0x03, std::string("\0", 1)));
}

/// A PKCS#7 SignedData whose signer is (issuer, serial), with the given certificates.
std::string pkcs7(const std::vector<std::string>& certs, const std::string& issuer, int serial) {
    std::string certSet;
    for (auto& c : certs) certSet += c;
    std::string signerInfo = seq(integer(1) + seq(name(issuer) + integer(serial)));
    std::string sd = seq(integer(1) + tlv(0x31, "") + seq(kData) + (certs.empty() ? "" : tlv(0xA0, certSet)) + tlv(0x31, signerInfo));
    return seq(kSignedData + tlv(0xA0, sd));
}

void put16(std::string& b, size_t o, uint32_t v) {
    b[o] = char(v & 0xFF);
    b[o + 1] = char((v >> 8) & 0xFF);
}
void put32(std::string& b, size_t o, uint32_t v) {
    put16(b, o, v & 0xFFFF);
    put16(b, o + 2, v >> 16);
}

struct PeOptions {
    bool signedFile = false;
    bool native = false;    // a driver
    bool appended = false;  // data after the section
    bool pe32 = false;
    std::string signature;  // default: a valid PKCS#7
};

/// A minimal PE image: headers, one section of 0x200 bytes, optionally a certificate table.
std::string makePe(const PeOptions& o = {}) {
    std::string b(0x400, '\0');
    b[0] = 'M';
    b[1] = 'Z';
    put32(b, 0x3C, 0x40);
    b.replace(0x40, 4, std::string("PE\0\0", 4));
    put16(b, 0x44, o.pe32 ? 0x14C : 0x8664);
    put16(b, 0x46, 1);  // sections
    uint32_t optSize = o.pe32 ? 224 : 240;
    put16(b, 0x54, optSize);
    size_t opt = 0x58;
    put16(b, opt, o.pe32 ? 0x10B : 0x20B);
    put16(b, opt + 68, o.native ? 1 : 3);
    size_t count = opt + (o.pe32 ? 92 : 108);
    put32(b, count, 16);
    size_t sec = opt + optSize;
    b.replace(sec, 5, ".text");
    put32(b, sec + 16, 0x200);  // SizeOfRawData
    put32(b, sec + 20, 0x200);  // PointerToRawData
    if (o.appended) b += std::string(64, 'X');
    if (o.signedFile) {
        std::string sig = o.signature.empty() ? pkcs7({certificate(7, "Test Root", "Test Signer")}, "Test Root", 7) : o.signature;
        std::string cert(8, '\0');
        put32(cert, 0, uint32_t(8 + sig.size()));
        put16(cert, 4, 0x0200);
        put16(cert, 6, 0x0002);
        cert += sig;
        while (cert.size() % 8) cert += '\0';
        put32(b, count + 4 + 4 * 8, uint32_t(b.size()));
        put32(b, count + 4 + 4 * 8 + 4, uint32_t(cert.size()));
        b += cert;
    }
    return b;
}

/// A cabinet header with the reserved area of a signed cabinet and the signature appended.
std::string makeSignedCab(const std::string& sig) {
    std::string b(60, '\0');
    b.replace(0, 4, "MSCF");
    put16(b, 30, 0x0004);
    put16(b, 36, 20);
    put32(b, 40, 0x00100000);
    put32(b, 44, 60);
    put32(b, 48, uint32_t(sig.size()));
    return b + sig;
}

std::string writeConfig(const std::string& name, const std::string& json) { return write(g_work / "config" / name, json); }

// ---- tests

void test_sha256() {
    CHECK_EQ(sha256Hex(""), std::string("e3b0c44298fc1c149afbf4c8996fb92427ae41e4649b934ca495991b7852b855"));
    CHECK_EQ(sha256Hex("abc"), std::string("ba7816bf8f01cfea414140de5dae2223b00361a396177a9cb410ff61f20015ad"));
    std::string million(1000000, 'a');
    CHECK_EQ(sha256Hex(million), std::string("cdc76e5c9914fb9281a1c7e284d73e67f1809a48a497200e046d39ccc7112cd0"));
    CHECK_EQ(sha256File(write(g_work / "abc.txt", "abc")), sha256Hex("abc"));
}

void test_glob() {
    CHECK(globMatch("payload/bin/*.dll", "payload/bin/app.dll"));
    CHECK(!globMatch("payload/bin/*.dll", "payload/bin/sub/app.dll"));
    CHECK(globMatch("payload/**/*.dll", "payload/bin/sub/app.dll"));
    CHECK(globMatch("payload/**/*.dll", "payload/app.dll"));  // ** is also no segment
    CHECK(globMatch("vendor/**", "vendor/a/b/c.exe"));
    CHECK(globMatch("*.DLL", "payload/deep/x.dll"));          // no / : the file name in any folder; case ignored
    CHECK(globMatch("payload\\bin\\a?.exe", "payload/bin/ab.exe"));
    CHECK(!globMatch("payload/bin/a?.exe", "payload/bin/a.exe"));
    CHECK(globMatch("../build/*.exe", "../build/app.exe"));
    CHECK(!globMatch("payload/*.exe", "other/payload/app.exe"));
}

void test_pe_detection() {
    // A PE file whatever its extension.
    auto dat = write(g_work / "pe" / "plugin.dat", makePe());
    auto info = inspectPe(dat);
    CHECK(info.isPe);
    CHECK(!info.hasSignature);
    CHECK(!info.kernelMode);
    CHECK(!info.appendedData);
    CHECK(inspectPe(write(g_work / "pe" / "x86.dll", makePe({false, false, false, true}))).isPe);
    // "MZ" without a PE header is not a PE file; neither is a text file named .exe.
    std::string mzOnly(512, '\0');
    mzOnly[0] = 'M';
    mzOnly[1] = 'Z';
    put32(mzOnly, 0x3C, 0x40);
    CHECK(!inspectPe(write(g_work / "pe" / "mz.exe", mzOnly)).isPe);
    CHECK(!inspectPe(write(g_work / "pe" / "text.exe", "MZ is not enough")).isPe);
    // The Security directory with a PKCS#7 WIN_CERTIFICATE.
    auto signedPe = inspectPe(write(g_work / "pe" / "signed.dll", makePe({true})));
    CHECK(signedPe.isPe);
    CHECK(signedPe.hasSignature);
    CHECK(!signedPe.appendedData);
    // A certificate table that is not PKCS#7 does not count.
    PeOptions junk;
    junk.signedFile = true;
    junk.signature = "not a signature";
    CHECK(!inspectPe(write(g_work / "pe" / "junk.dll", makePe(junk))).hasSignature);
    // Drivers and appended data.
    CHECK(inspectPe(write(g_work / "pe" / "driver.sys", makePe({true, true}))).kernelMode);
    CHECK(inspectPe(write(g_work / "pe" / "sfx.exe", makePe({false, false, true}))).appendedData);
    CHECK(inspectPe(write(g_work / "pe" / "sfx-signed.exe", makePe({true, false, true}))).appendedData);
    // A real PE file: this test executable.
    auto real = inspectPe(g_self);
    CHECK(real.isPe);
    CHECK(!real.kernelMode);
}

void test_pkcs7() {
    std::string leaf = certificate(9, "Test Root", "Test Signer");
    std::string root = certificate(1, "Test Root", "Test Root");
    std::string sig = pkcs7({root, leaf}, "Test Root", 9);
    CHECK(isPkcs7SignedData(sig));
    CHECK(!isPkcs7SignedData(seq(kData)));
    CHECK(!isPkcs7SignedData("garbage"));
    // The signer's certificate is found by issuer and serial number, not by position.
    CHECK(signerCertificate(sig) == leaf);
    CHECK(signerCertificate(pkcs7({}, "Test Root", 9)).empty());
}

void test_scripts_and_cabinets() {
    CHECK(isScriptExtension(".ps1", false));
    CHECK(isScriptExtension(".psd1", false));
    CHECK(isScriptExtension(".vbs", false));
    CHECK(isScriptExtension(".wsf", false));
    CHECK(!isScriptExtension(".js", false));
    CHECK(isScriptExtension(".js", true));
    CHECK(!isScriptExtension(".bat", true));
    CHECK(!scriptHasSignature(write(g_work / "s" / "a.ps1", "Write-Host hi\r\n")));
    CHECK(scriptHasSignature(write(g_work / "s" / "b.ps1", "Write-Host hi\r\n# SIG # Begin signature block\r\n# MII...\r\n")));
    std::string utf16;
    for (char c : std::string("Write-Host hi\r\n# SIG # Begin signature block\r\n")) {
        utf16 += c;
        utf16 += '\0';
    }
    CHECK(scriptHasSignature(write(g_work / "s" / "c.psm1", "\xFF\xFE" + utf16)));
    CHECK(scriptHasSignature(write(g_work / "s" / "d.vbs", "WScript.Echo 1\r\n'' SIG '' Begin signature block\r\n")));
    CHECK(!scriptHasSignature(write(g_work / "s" / "e.vbs", "WScript.Echo 1\r\n# SIG # Begin signature block\r\n")));
    CHECK(scriptHasSignature(write(g_work / "s" / "f.js", "x()\r\n// SIG // Begin signature block\r\n")));
    CHECK(scriptHasSignature(write(g_work / "s" / "g.wsf", "<job><script/></job><signature>\r\n** SIG ** x</signature>")));

    std::string sig = pkcs7({certificate(3, "R", "S")}, "R", 3);
    auto cab = write(g_work / "cab" / "signed.cab", makeSignedCab(sig));
    CHECK(cabinetSignature(cab) == sig);
    CHECK(hasSignature(cab, Kind::Cab));
    std::string unsignedCab(36, '\0');
    unsignedCab.replace(0, 4, "MSCF");
    CHECK(!hasSignature(write(g_work / "cab" / "unsigned.cab", unsignedCab), Kind::Cab));
    CHECK(packageSignature(cab).empty());  // not a compound file
}

/// A package with one component per file (sources relative to `base`).
ir::Package package(const fs::path& base, const std::vector<std::string>& files) {
    ir::Package pkg;
    pkg.baseDir = base.u8string();
    pkg.product.name = "Sign Test";
    pkg.product.version = "1.0.0";
    ir::Component c;
    c.id = "App";
    for (size_t i = 0; i < files.size(); ++i) {
        ir::File f;
        f.source = (base / fs::u8path(files[i])).u8string();
        f.where = "components.App.files[" + std::to_string(i) + "]";
        c.files.push_back(f);
    }
    pkg.components.push_back(c);
    return pkg;
}

const PlanEntry* entry(const std::vector<PlanEntry>& plan, const std::string& display) {
    for (auto& e : plan)
        if (e.item.display == display) return &e;
    return nullptr;
}

fs::path makePayload() {
    auto base = g_work / "plan";
    write(base / "payload/app.exe", makePe());
    write(base / "payload/app-copy.exe", makePe());
    write(base / "payload/plugin.dat", makePe({false, true}));  // a PE file of another content
    write(base / "payload/presigned.dll", makePe({true}));
    write(base / "payload/driver.sys", makePe({true, true}));
    write(base / "payload/sfx.exe", makePe({false, false, true}));
    write(base / "payload/setup.ps1", "Write-Host hi\r\n");
    write(base / "payload/web/app.js", "console.log(1)\n");
    write(base / "payload/readme.txt", "readme\n");
    write(base / "payload/vendor/x.dll", makePe({false, false, false, true}));
    write(base / "payload/helper.dll", makePe({false, true, true}));
    return base;
}

void test_plan() {
    auto base = makePayload();
    auto pkg = package(base, {"payload/app.exe", "payload/app-copy.exe", "payload/plugin.dat", "payload/presigned.dll",
                              "payload/driver.sys", "payload/sfx.exe", "payload/setup.ps1", "payload/web/app.js",
                              "payload/readme.txt", "payload/vendor/x.dll"});
    pkg.msi.binaries.push_back({"Helper", (base / "payload/helper.dll").u8string()});
    auto caHost = write(base / "work/cahost.dll", makePe({true}));
    ir::Signing policy;
    policy.exclude = {"payload/vendor/**", "nothing/**"};
    Diagnostics d;
    auto plan = makePlan(candidates(pkg, caHost), policy, d);
    CHECK_EQ(plan.size(), size_t(12));
    auto action = [&](const std::string& n) { auto* e = entry(plan, n); return e ? e->action : Action::Skip; };
    CHECK(action("payload/app.exe") == Action::Sign);
    CHECK(action("payload/app-copy.exe") == Action::Copy);  // same content: signed once
    CHECK_EQ(entry(plan, "payload/app-copy.exe")->duplicateOf, std::string("components.App.files[0]"));
    CHECK(action("payload/plugin.dat") == Action::Sign);    // a PE file by its headers
    CHECK(entry(plan, "payload/plugin.dat")->kind == Kind::Pe);
    CHECK(action("payload/presigned.dll") == Action::Skip);
    CHECK(entry(plan, "payload/presigned.dll")->reason.find("already signed") != std::string::npos);
    CHECK(action("payload/driver.sys") == Action::Skip);
    CHECK(action("payload/setup.ps1") == Action::Sign);
    CHECK(entry(plan, "payload/setup.ps1")->kind == Kind::Script);
    CHECK(action("payload/web/app.js") == Action::Skip);    // .js only when included
    CHECK(action("payload/readme.txt") == Action::Skip);
    CHECK(entry(plan, "payload/readme.txt")->reason == "not a PE file or script");
    CHECK(action("payload/vendor/x.dll") == Action::Skip);
    CHECK(entry(plan, "payload/vendor/x.dll")->reason.find("excluded") != std::string::npos);
    CHECK(action("payload/helper.dll") == Action::Sign);    // the Binary table
    CHECK(entry(plan, "payload/helper.dll")->item.origin == Origin::Binary);
    // The CA host: always signed, replacing its signature, even though it is signed.
    CHECK(plan.back().item.origin == Origin::CaHost);
    CHECK(plan.back().action == Action::Sign);
    CHECK(plan.back().replace);
    // Warnings: appended data (sfx.exe and helper.dll), a pattern matching nothing.
    CHECK(hasCode(d, "KOMPOU0416"));
    CHECK(hasCode(d, "KOMPOU0424"));
    CHECK(!d.hasErrors());
    auto lines = formatPlan(plan);
    CHECK(lines.back().find("6 file(s) to sign, 1 copied from a signed file, 5 skipped") != std::string::npos);

    // include: a .js file is signed; a file that is neither a PE file nor a script is an error.
    ir::Signing inc;
    inc.include = {"payload/web/*.js"};
    Diagnostics d2;
    auto plan2 = makePlan(candidates(pkg, {}), inc, d2);
    CHECK(entry(plan2, "payload/web/app.js")->action == Action::Sign);
    CHECK(!d2.hasErrors());
    inc.include = {"*.txt"};
    Diagnostics d3;
    makePlan(candidates(pkg, {}), inc, d3);
    CHECK(hasCode(d3, "KOMPOU0414"));
    // exclude wins over include.
    inc.include = {"payload/web/*.js"};
    inc.exclude = {"payload/web/**"};
    Diagnostics d3b;
    CHECK(entry(makePlan(candidates(pkg, {}), inc, d3b), "payload/web/app.js")->action == Action::Skip);

    // replace: a signed DLL is re-signed; a signed driver keeps its signature.
    ir::Signing replace;
    replace.alreadySigned = "replace";
    Diagnostics d4;
    auto plan4 = makePlan(candidates(pkg, {}), replace, d4);
    CHECK(entry(plan4, "payload/presigned.dll")->action == Action::Sign);
    CHECK(entry(plan4, "payload/presigned.dll")->replace);
    CHECK(entry(plan4, "payload/driver.sys")->action == Action::Skip);
    CHECK(hasCode(d4, "KOMPOU0415"));
    // append: the driver gets a signature added.
    ir::Signing append;
    append.alreadySigned = "append";
    Diagnostics d5;
    auto plan5 = makePlan(candidates(pkg, {}), append, d5);
    CHECK(entry(plan5, "payload/driver.sys")->action == Action::Sign);
    CHECK(entry(plan5, "payload/driver.sys")->append);
    CHECK(!hasCode(d5, "KOMPOU0415"));
}

void test_config() {
    Diagnostics d;
    Config c;
    auto good = writeConfig("good.json", R"({
      "$schema": "https://example/signing.schema.json",
      "signer": "jsign",
      "jsign": { "jar": "tools/jsign.jar" },
      "keystore": { "type": "pkcs12", "file": "codesign.pfx", "passwordEnv": "PFX_PASSWORD" },
      "timestamp": { "urls": ["http://ts1.example", "http://ts2.example"], "retries": 2, "retryWait": 0 }
    })");
    CHECK(loadConfig(good, c, d));
    dump(d);
    CHECK(c.signer == SignerType::Jsign);
    CHECK_EQ(c.keystore.passwordEnv, std::string("PFX_PASSWORD"));
    CHECK_EQ(fs::u8path(c.keystore.file).filename().u8string(), std::string("codesign.pfx"));
    CHECK(fs::u8path(c.keystore.file).is_absolute());  // relative to signing.json
    CHECK_EQ(c.timestamp.urls.size(), size_t(2));
    CHECK_EQ(c.timestamp.retries, 2);

    auto expect = [](const std::string& file, const std::string& json, const std::string& code) {
        Diagnostics x;
        Config cc;
        loadConfig(writeConfig(file, json), cc, x);
        if (!hasCode(x, code)) {
            std::fprintf(stderr, "  %s: expected %s\n", file.c_str(), code.c_str());
            dump(x);
        }
        CHECK(hasCode(x, code));
    };
    const std::string ts = R"("timestamp": "none")";
    const std::string jsign = R"("signer": "jsign", "jsign": { "jar": "j.jar" }, )";
    expect("secret.json", "{" + jsign + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X", "password": "hunter2" }, )" + ts + "}",
           "KOMPOU0402");
    expect("envvalue.json", "{" + jsign + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "hunter2!" }, )" + ts + "}",
           "KOMPOU0402");
    expect("unknown.json", "{" + jsign + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X" }, "timestmp": "none"})",
           "KOMPOU0401");
    expect("nots.json", "{" + jsign + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X" }})", "KOMPOU0404");
    expect("nourls.json", "{" + jsign + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X" }, "timestamp": {}})",
           "KOMPOU0404");
    expect("badjson.json", "{ \"signer\": ", "KOMPOU0400");
    expect("jsignstore.json", "{" + jsign + R"("keystore": { "type": "certStore", "thumbprint": "AB" }, )" + ts + "}", "KOMPOU0403");
    expect("esignertool.json", R"({"signer": "signtool", "keystore": { "type": "esigner", "credentialId": "c", "usernameEnv": "U",
           "passwordEnv": "P", "totpSecretEnv": "T" }, )" + ts + "}", "KOMPOU0403");
    expect("placeholder.json", R"({"signer": "command", "command": { "sign": "tool {filez}" }, )" + ts + "}", "KOMPOU0411");
    expect("filesinside.json", R"({"signer": "command", "command": { "sign": ["tool", "--in={files}"] }, )" + ts + "}", "KOMPOU0411");
    expect("nofile.json", R"({"signer": "command", "command": { "sign": "tool --all" }, )" + ts + "}", "KOMPOU0411");
    expect("tsnone.json", R"({"signer": "command", "command": { "sign": "tool -t {timestampUrl} {files}" }, )" + ts + "}", "KOMPOU0411");
    expect("tsmissing.json", R"({"signer": "command", "command": { "sign": "tool {files}" }, "timestamp": { "urls": ["http://t"] }})",
           "KOMPOU0411");
    Diagnostics missing;
    Config cm;
    CHECK(!loadConfig((g_work / "config" / "nope.json").u8string(), cm, missing));
    CHECK(hasCode(missing, "KOMPOU0400"));

    // A command written as one string: quotes group, backslashes stay.
    auto words = splitTemplate(R"(C:\tools\my sign.exe --desc "Kompou App" 'a b' "x\"y" {files})");
    std::vector<std::string> expected = {"C:\\tools\\my", "sign.exe", "--desc", "Kompou App", "a b", "x\"y", "{files}"};
    CHECK(words == expected);
    CHECK(splitTemplate(R"("C:\Program Files\tool.exe" {file})") == (std::vector<std::string>{"C:\\Program Files\\tool.exe", "{file}"}));
}

/// A runner that records every invocation and answers with scripted exit codes (0 when none is left).
struct Recorder {
    std::vector<Invocation> calls;
    std::vector<int> exitCodes;
    Runner runner() {
        return [this](const Invocation& i) {
            calls.push_back(i);
            ProcessResult r;
            r.exitCode = exitCodes.empty() ? 0 : exitCodes.front();
            if (!exitCodes.empty()) exitCodes.erase(exitCodes.begin());
            r.output = "tool output with secret s3cr3t-value";
            return r;
        };
    }
};

bool contains(const std::vector<std::string>& v, const std::string& s) { return std::find(v.begin(), v.end(), s) != v.end(); }
bool anyContains(const std::vector<std::string>& v, const std::string& s) {
    for (auto& x : v)
        if (x.find(s) != std::string::npos) return true;
    return false;
}

void setEnv(const std::string& name, const std::string& value) {
#ifdef _WIN32
    SetEnvironmentVariableW(widen(name).c_str(), value.empty() ? nullptr : widen(value).c_str());
#else
    if (value.empty()) unsetenv(name.c_str());
    else setenv(name.c_str(), value.c_str(), 1);
#endif
}

std::unique_ptr<Signer> signer(const std::string& json, Recorder& rec, Secrets& secrets, Diagnostics& d, std::vector<std::string>* log = nullptr) {
    Config c;
    if (!loadConfig(writeConfig("signer.json", json), c, d)) return nullptr;
    static Config keep;  // the signer keeps a reference
    keep = c;
    SignerOptions o;
    o.runner = rec.runner();
    o.checkTools = false;
    o.sleep = [](int) {};
    o.workDir = (g_work / "signer").u8string();
    fs::create_directories(o.workDir);
    o.log = [log](const std::string& line) {
        if (log) log->push_back(line);
    };
    return makeSigner(keep, secrets, o, d);
}

void test_jsign_arguments() {
    setEnv("KOMPOU_T_PFX", "s3cr3t-value");
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        auto s = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "KOMPOU_T_PFX", "alias": "me" },
            "timestamp": { "urls": ["http://ts1", "http://ts2"], "retries": 4, "retryWait": 7 }})", rec, secrets, d, &log);
        CHECK(s != nullptr);
        dump(d);
        if (!s) return;
        CHECK(s->sign({"a.exe", "b dir/c.dll"}, {Kind::Pe, "Kompou App", "https://example", true, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(1));
        auto& a = rec.calls[0].args;
        CHECK_EQ(rec.calls[0].exe, std::string("java"));
        CHECK(a[0] == "-jar");
        CHECK(contains(a, "PKCS12"));
        CHECK(contains(a, "env:KOMPOU_T_PFX"));        // the secret stays in the environment
        CHECK(!anyContains(a, "s3cr3t-value"));
        CHECK(contains(a, "--alias") && contains(a, "me"));
        CHECK(contains(a, "SHA-256"));
        CHECK(contains(a, "Kompou App"));              // one argument with its space
        CHECK(contains(a, "http://ts1,http://ts2"));   // jsign moves on to the next server
        CHECK(contains(a, "RFC3161"));
        CHECK(contains(a, "4") && contains(a, "7"));
        CHECK(contains(a, "--replace"));
        CHECK(a.back() == "b dir/c.dll");
        for (auto& line : log) CHECK(line.find("s3cr3t-value") == std::string::npos);
        // A failing run: KOMPOU0409, with the secret masked in the tool's output.
        rec.exitCodes = {1};
        Diagnostics f;
        CHECK(!s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, f));
        CHECK(hasCode(f, "KOMPOU0409"));
        for (auto& x : f.items) CHECK(x.message.find("s3cr3t-value") == std::string::npos);
        CHECK(f.items[0].message.find("***") != std::string::npos);
    }
    {
        // Azure Artifact Signing.
        setEnv("KOMPOU_T_TOKEN", "token-value");
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "artifactSigning", "endpoint": "weu.codesigning.azure.net", "account": "contoso",
                          "profile": "release", "accessTokenEnv": "KOMPOU_T_TOKEN" },
            "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->sign({"a.msi"}, {Kind::Msi, "Kompou App", "", true, false}, d));
        auto& a = rec.calls[0].args;
        CHECK(contains(a, "TRUSTEDSIGNING"));
        CHECK(contains(a, "weu.codesigning.azure.net"));
        CHECK(contains(a, "contoso/release"));
        CHECK(contains(a, "env:KOMPOU_T_TOKEN"));
        CHECK(!anyContains(a, "token-value"));
        CHECK(rec.calls[0].env.empty());
    }
    {
        // SSL.com eSigner: "user|password" in the child's environment only.
        setEnv("KOMPOU_T_USER", "alice");
        setEnv("KOMPOU_T_PASS", "pa55word");
        setEnv("KOMPOU_T_TOTP", "totp-secret");
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        auto s = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "esigner", "credentialId": "8b072e22-7685-4771-b5c6-48e46614915f", "usernameEnv": "KOMPOU_T_USER",
                          "passwordEnv": "KOMPOU_T_PASS", "totpSecretEnv": "KOMPOU_T_TOTP", "endpoint": "https://cs-try.ssl.com" },
            "timestamp": { "urls": ["http://ts.ssl.com"] }})", rec, secrets, d, &log);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, d));
        auto& inv = rec.calls[0];
        CHECK(contains(inv.args, "ESIGNER"));
        CHECK(contains(inv.args, "env:KOMPOU_JSIGN_STOREPASS"));
        CHECK(contains(inv.args, "env:KOMPOU_T_TOTP"));
        CHECK(contains(inv.args, "8b072e22-7685-4771-b5c6-48e46614915f"));
        CHECK(contains(inv.args, "https://cs-try.ssl.com"));
        CHECK(!anyContains(inv.args, "pa55word") && !anyContains(inv.args, "totp-secret"));
        CHECK_EQ(inv.env.size(), size_t(1));
        CHECK(inv.env[0] == (std::pair<std::string, std::string>{"KOMPOU_JSIGN_STOREPASS", "alice|pa55word"}));
        CHECK(secrets.mask("x alice|pa55word y pa55word totp-secret") == "x *** y *** ***");
    }
    {
        // A secret that is not set stops before anything runs.
        setEnv("KOMPOU_T_UNSET", "");
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "KOMPOU_T_UNSET" }, "timestamp": "none"})", rec, secrets, d);
        CHECK(s == nullptr);
        CHECK(hasCode(d, "KOMPOU0406"));
        CHECK(rec.calls.empty());
    }
    {
        // "timestamp": "none": no --tsaurl at all (jsign then adds no timestamp).
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "KOMPOU_T_PFX" }, "timestamp": "none"})", rec, secrets, d);
        CHECK(s && s->sign({"a.exe"}, {Kind::Pe, "", "", false, true}, d));
        CHECK(!rec.calls.empty() && !contains(rec.calls[0].args, "--tsaurl") && !contains(rec.calls[0].args, "--replace"));
    }
}

void test_signtool_arguments() {
    setEnv("KOMPOU_T_PFX", "s3cr3t-value");
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        auto s = signer(R"({"signer": "signtool", "signtool": { "path": "signtool.exe" },
            "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "KOMPOU_T_PFX" },
            "timestamp": { "urls": ["http://ts1", "http://ts2"], "retries": 1, "retryWait": 0 }})", rec, secrets, d, &log);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(hasCode(d, "KOMPOU0425"));  // the password is on signtool's command line
        // ts1 fails twice (both attempts), ts2 works: the signing itself runs once.
        rec.exitCodes = {0, 1, 1, 0};
        CHECK(s->sign({"a.exe", "b.dll"}, {Kind::Pe, "Kompou App", "", false, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(4));
        CHECK(rec.calls[0].args[0] == "sign");
        CHECK(contains(rec.calls[0].args, "/f") && contains(rec.calls[0].args, "/p") && contains(rec.calls[0].args, "SHA256"));
        CHECK(!contains(rec.calls[0].args, "/tr"));
        CHECK(!contains(rec.calls[0].args, "/as"));
        CHECK(rec.calls[1].args[0] == "timestamp" && contains(rec.calls[1].args, "http://ts1"));
        CHECK(contains(rec.calls[2].args, "http://ts1"));
        CHECK(rec.calls[3].args[0] == "timestamp" && contains(rec.calls[3].args, "http://ts2"));
        CHECK(contains(rec.calls[3].args, "a.exe") && contains(rec.calls[3].args, "b.dll"));
        for (auto& line : log) CHECK(line.find("s3cr3t-value") == std::string::npos);
        CHECK(anyContains(log, "/p ***"));
        // Every server fails: KOMPOU0410.
        rec.calls.clear();
        rec.exitCodes = {0, 1, 1, 1, 1};
        Diagnostics f;
        CHECK(!s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, f));
        CHECK(hasCode(f, "KOMPOU0410"));
        CHECK_EQ(rec.calls.size(), size_t(5));
        // append: /as, and the timestamp while signing.
        rec.calls.clear();
        Diagnostics g;
        CHECK(s->sign({"a.exe"}, {Kind::Pe, "", "", false, true}, g));
        CHECK(contains(rec.calls[0].args, "/as") && contains(rec.calls[0].args, "/tr"));
    }
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "signtool", "keystore": { "type": "certStore", "thumbprint": "0123ABCD", "store": "My", "machineStore": true },
            "timestamp": "none"})", rec, secrets, d);
        CHECK(s && s->sign({"a.msi"}, {Kind::Msi, "Kompou App", "", true, false}, d));
        auto& a = rec.calls[0].args;
        CHECK(contains(a, "/sha1") && contains(a, "0123ABCD") && contains(a, "/s") && contains(a, "My") && contains(a, "/sm"));
        CHECK(contains(a, "/d") && contains(a, "Kompou App"));
        CHECK_EQ(rec.calls.size(), size_t(1));  // no timestamp step
    }
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "signtool", "keystore": { "type": "artifactSigning", "endpoint": "weu.codesigning.azure.net",
            "account": "contoso", "profile": "release", "dlib": "dlib/Azure.CodeSigning.Dlib.dll" },
            "timestamp": { "urls": ["http://timestamp.acs.microsoft.com"] }})", rec, secrets, d);
        CHECK(s && s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, d));
        auto& a = rec.calls[0].args;
        CHECK(contains(a, "/dlib") && contains(a, "/dmdf"));
        auto metadata = read(a[std::find(a.begin(), a.end(), "/dmdf") - a.begin() + 1]);
        CHECK(metadata.find("\"https://weu.codesigning.azure.net\"") != std::string::npos);
        CHECK(metadata.find("\"contoso\"") != std::string::npos && metadata.find("\"release\"") != std::string::npos);
        CHECK(rec.calls[1].args[0] == "timestamp");
    }
}

void test_command_arguments() {
    setEnv("KOMPOU_T_KEY", "key-value");
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        auto s = signer(R"({"signer": "command",
            "command": { "sign": "mysign --desc {description} --kind {kind} --key={env:KOMPOU_T_KEY} {files}" }, "timestamp": "none"})",
                        rec, secrets, d, &log);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->sign({"a.exe", "dir with space/b.dll"}, {Kind::Pe, "Kompou App", "", false, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(1));
        std::vector<std::string> expected = {"--desc", "Kompou App", "--kind", "pe", "--key=key-value", "a.exe", "dir with space/b.dll"};
        CHECK(rec.calls[0].args == expected);
        CHECK_EQ(rec.calls[0].exe, std::string("mysign"));
        for (auto& line : log) CHECK(line.find("key-value") == std::string::npos);
    }
    {
        // {file}: one run per file; {timestampUrl} in the sign command: the next server reruns it.
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "command", "command": { "sign": ["mysign", "--in", "{file}", "--ts", "{timestampUrl}", "--url", "{url}"] },
            "timestamp": { "urls": ["http://ts1", "http://ts2"], "retries": 0 }})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        rec.exitCodes = {1, 0, 0};
        CHECK(s->sign({"a.ps1", "b.ps1"}, {Kind::Script, "", "https://example", false, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(3));
        CHECK(rec.calls[0].args == (std::vector<std::string>{"--in", "a.ps1", "--ts", "http://ts1", "--url", "https://example"}));
        CHECK(contains(rec.calls[1].args, "a.ps1") && contains(rec.calls[1].args, "http://ts2"));
        CHECK(contains(rec.calls[2].args, "b.ps1") && contains(rec.calls[2].args, "http://ts2"));
    }
    {
        // A separate timestamp command: the signing is not repeated.
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "command", "command": { "sign": "mysign {files}", "timestamp": "mystamp {timestampUrl} {files}" },
            "timestamp": { "urls": ["http://ts1", "http://ts2"], "retries": 0 }})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        rec.exitCodes = {0, 1, 0};
        CHECK(s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(3));
        CHECK_EQ(rec.calls[0].exe, std::string("mysign"));
        CHECK(rec.calls[1].exe == "mystamp" && contains(rec.calls[1].args, "http://ts1"));
        CHECK(rec.calls[2].exe == "mystamp" && contains(rec.calls[2].args, "http://ts2"));
    }
}

void test_tools_found() {
    // .bat and .cmd are refused (Windows would run them through cmd.exe); a missing program is reported.
    CHECK(isBatchFile("C:/x/sign.BAT"));
    CHECK(isBatchFile("sign.cmd"));
    CHECK(!isBatchFile("sign.exe"));
    write(g_work / "config" / "sign.bat", "@echo off\r\n");
    Config c;
    Diagnostics d;
    loadConfig(writeConfig("bat.json", R"({"signer": "command", "command": { "sign": ["./sign.bat", "{files}"] }, "timestamp": "none"})"), c, d);
    Secrets secrets;
    SignerOptions o;
    CHECK(makeSigner(c, secrets, o, d) == nullptr);
    CHECK(hasCode(d, "KOMPOU0408"));
    Config c2;
    Diagnostics d2;
    loadConfig(writeConfig("missing.json", R"({"signer": "command", "command": { "sign": ["./no-such-signer.exe", "{files}"] }, "timestamp": "none"})"),
               c2, d2);
    CHECK(makeSigner(c2, secrets, o, d2) == nullptr);
    CHECK(hasCode(d2, "KOMPOU0407"));
    // A long list of files is split into several runs.
    std::vector<std::string> many(2000, std::string(40, 'f'));
    auto b = batches(many, 200);
    CHECK(b.size() > 1);
    size_t total = 0;
    for (auto& x : b) total += x.size();
    CHECK_EQ(total, many.size());
    CHECK(!findExecutable(g_self, {}).empty());
    CHECK(findExecutable("kompou-no-such-tool", {}).empty());
}

void test_environment_of_child() {
    // The child gets the extra variables; this process does not.
    setEnv("KOMPOU_T_CHILD", "parent");
    auto r = runProcess(g_self, {"--print-env", "KOMPOU_T_CHILD"}, {{"KOMPOU_T_CHILD", "child value"}, {"KOMPOU_T_NEW", "x"}});
    CHECK_EQ(r.exitCode, 0);
    CHECK_EQ(r.output, std::string("child value"));
    r = runProcess(g_self, {"--print-env", "KOMPOU_T_NEW"}, {{"KOMPOU_T_NEW", "x=y z"}});
    CHECK_EQ(r.output, std::string("x=y z"));
    r = runProcess(g_self, {"--print-env", "KOMPOU_T_CHILD"});
    CHECK_EQ(r.output, std::string("parent"));
    CHECK_EQ(getEnvironment("KOMPOU_T_NEW").has_value(), false);
}

/// A signer that does not sign (to test the check after signing).
struct NoOpSigner : Signer {
    const char* name() const override { return "no-op"; }
    bool sign(const std::vector<std::string>&, const SignContext&, Diagnostics&) override { return true; }
};

void test_stage() {
    auto base = g_work / "stage-src";
    write(base / "payload/app.exe", makePe());
    write(base / "payload/copy.exe", makePe());
    write(base / "payload/readme.txt", "readme\n");
    write(base / "payload/setup.ps1", "Write-Host hi\r\n");
    auto pkg = package(base, {"payload/app.exe", "payload/copy.exe", "payload/readme.txt", "payload/setup.ps1"});
    auto before = read((base / "payload/app.exe").u8string());
    auto dir = g_work / "staging";

    // A folder that is not empty and not a staging folder is refused.
    write(g_work / "occupied/keep.txt", "mine");
    Stage occupied;
    Diagnostics d0;
    CHECK(!prepareStage(pkg, {}, (g_work / "occupied").u8string(), false, occupied, d0));
    CHECK(hasCode(d0, "KOMPOU0417"));
    CHECK(fs::exists(g_work / "occupied/keep.txt"));
    Stage notStaging;
    CHECK(!readStage((g_work / "occupied").u8string(), notStaging, d0));

    Stage st;
    Diagnostics d;
    CHECK(prepareStage(pkg, {}, dir.u8string(), false, st, d));
    dump(d);
    CHECK_EQ(st.policy.description, std::string("Sign Test"));  // product.name by default
    CHECK(fs::is_regular_file(dir / kStageFile));

    // The real signing tools are replaced by this executable (--fake-sign appends a signature).
    Config c;
    Diagnostics dc;
    loadConfig(writeConfig("fake.json", "{\"signer\": \"command\", \"command\": { \"sign\": [" + jsonQuote(g_self) +
                                            ", \"--fake-sign\", \"{files}\"] }, \"timestamp\": \"none\"}"),
               c, dc);
    dump(dc);
    Secrets secrets;
    SignerOptions o;
    auto s = makeSigner(c, secrets, o, dc);
    CHECK(s != nullptr);
    if (!s) return;

    // A package built before the payload is signed: KOMPOU0419.
    std::string caHost;
    auto pkg0 = pkg;
    Diagnostics d1;
    CHECK(!applyStage(pkg0, st, caHost, d1));
    CHECK(hasCode(d1, "KOMPOU0419"));

    // A tool that reports success without signing: KOMPOU0412.
    NoOpSigner noop;
    Stage st2 = st;
    Diagnostics d2;
    CHECK(!signPayload(st2, noop, c, secrets, d2, [](const std::string&) {}));
    CHECK(hasCode(d2, "KOMPOU0412"));
    CHECK(!st2.payloadSigned);

    Diagnostics d3;
    CHECK(signPayload(st, *s, c, secrets, d3, [](const std::string&) {}));
    dump(d3);
    CHECK(st.payloadSigned);
    CHECK(read((base / "payload/app.exe").u8string()) == before);  // the input is not changed
    // Round trip through kompou-stage.json.
    Stage back;
    Diagnostics d4;
    CHECK(readStage(dir.u8string(), back, d4));
    CHECK(back.payloadSigned);
    CHECK_EQ(back.entries.size(), st.entries.size());
    auto pkg1 = pkg;
    CHECK(applyStage(pkg1, back, caHost, d4));
    dump(d4);
    CHECK(hasSignature(pkg1.components[0].files[0].source, Kind::Pe));
    CHECK(hasSignature(pkg1.components[0].files[1].source, Kind::Pe));  // the copy of the signed duplicate
    CHECK(pkg1.components[0].files[2].source == pkg.components[0].files[2].source);  // skipped: the input itself
    CHECK(hasSignature(pkg1.components[0].files[3].source, Kind::Script));

    // A source rebuilt after staging, and a definition with a new file: KOMPOU0418.
    write(base / "payload/app.exe", makePe({false, false, false, true}));
    auto pkg2 = pkg;
    Diagnostics d5;
    CHECK(!applyStage(pkg2, back, caHost, d5));
    CHECK(hasCode(d5, "KOMPOU0418"));
    write(base / "payload/app.exe", before);
    auto pkg3 = package(base, {"payload/app.exe", "payload/copy.exe", "payload/readme.txt", "payload/setup.ps1", "payload/new.txt"});
    write(base / "payload/new.txt", "new");
    Diagnostics d6;
    CHECK(!applyStage(pkg3, back, caHost, d6));
    CHECK(hasCode(d6, "KOMPOU0418"));

    // The verify command: this executable exiting with 1 rejects the file (KOMPOU0413).
    Config v = c;
    v.verify = {g_self, "--exit", "1", "{file}"};
    Diagnostics d7;
    CHECK(!runVerifyCommand(v, pkg1.components[0].files[0].source, secrets, d7, [](const std::string&) {}));
    CHECK(hasCode(d7, "KOMPOU0413"));
    v.verify = {g_self, "--exit", "0", "{file}"};
    Diagnostics d8;
    CHECK(runVerifyCommand(v, pkg1.components[0].files[0].source, secrets, d8, [](const std::string&) {}));
}

/// A signer that "signs" cabinets with a signature that names no certificate.
struct CertlessCabSigner : Signer {
    const char* name() const override { return "certless"; }
    bool sign(const std::vector<std::string>& files, const SignContext&, Diagnostics&) override {
        for (auto& f : files) write(fs::u8path(f), makeSignedCab(pkcs7({}, "R", 1)));
        return true;
    }
};

struct CabSigner : Signer {
    const char* name() const override { return "cab"; }
    bool sign(const std::vector<std::string>& files, const SignContext&, Diagnostics&) override {
        for (auto& f : files) write(fs::u8path(f), makeSignedCab(pkcs7({certificate(5, "R", "Cab Signer")}, "R", 5)));
        return true;
    }
};

void test_cabinet_rows() {
    // External cabinets: the signer certificate goes into MsiDigitalCertificate, one row per cabinet into
    // MsiDigitalSignature (keyed by the Media row's DiskId).
    msi::Database db;
    db.table("Media").add({{"DiskId", 1}, {"LastSequence", 2}, {"Cabinet", std::string("product1.cab")}});
    db.table("Media").add({{"DiskId", 2}, {"LastSequence", 4}, {"Cabinet", std::string("product2.cab")}});
    auto dir = g_work / "cabs";
    std::vector<std::string> cabs = {write(dir / "product1.cab", "x"), write(dir / "product2.cab", "y")};
    ir::Signing policy;
    CabSigner signer;
    Diagnostics d;
    CHECK(signCabinetsBeforeWrite(cabs, db, signer, policy, dir.u8string(), d, [](const std::string&) {}));
    dump(d);
    CHECK_EQ(db.table("MsiDigitalCertificate").rows.size(), size_t(1));  // one certificate for both
    CHECK_EQ(db.table("MsiDigitalSignature").rows.size(), size_t(2));
    CHECK(std::get<std::string>(db.table("MsiDigitalSignature").rows[1][1]) == "2");
    auto certFile = std::get<msi::StreamSource>(db.table("MsiDigitalCertificate").rows[0][1]).path;
    CHECK(read(certFile) == certificate(5, "R", "Cab Signer"));
    // Without verifyExternalCabinets the cabinets are signed but no rows are added.
    msi::Database db2;
    db2.table("Media").add({{"DiskId", 1}, {"LastSequence", 2}, {"Cabinet", std::string("product1.cab")}});
    policy.verifyExternalCabinets = false;
    Diagnostics d2;
    CHECK(signCabinetsBeforeWrite({cabs[0]}, db2, signer, policy, dir.u8string(), d2, [](const std::string&) {}));
    CHECK(!db2.has("MsiDigitalSignature"));
    // A cabinet signature without the signer's certificate: KOMPOU0420.
    policy.verifyExternalCabinets = true;
    CertlessCabSigner certless;
    Diagnostics d3;
    CHECK(!signCabinetsBeforeWrite({cabs[0]}, db2, certless, policy, dir.u8string(), d3, [](const std::string&) {}));
    CHECK(hasCode(d3, "KOMPOU0420"));
}

} // namespace

int main(int argc, char** argv) {
    // Helper modes: this executable stands in for the tools the code runs.
    if (argc >= 3 && std::string(argv[1]) == "--print-env") {
        auto v = getEnvironment(argv[2]);
        std::fputs(v ? v->c_str() : "", stdout);
        return 0;
    }
    if (argc >= 3 && std::string(argv[1]) == "--exit") return std::atoi(argv[2]);
    if (argc >= 2 && std::string(argv[1]) == "--fake-sign") {
        // PE files get a certificate table, scripts a signature block.
        for (int i = 2; i < argc; ++i) {
            std::string p = argv[i];
            if (toLowerAscii(fs::u8path(p).extension().u8string()) == ".ps1") std::ofstream(fs::u8path(p), std::ios::app | std::ios::binary) << "\r\n# SIG # Begin signature block\r\n";
            else write(fs::u8path(p), makePe({true}));
        }
        return 0;
    }
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_sign_tests <work dir>\n");
        return 2;
    }
    std::error_code ec;
    g_self = fs::absolute(fs::u8path(argv[0]), ec).u8string();
#ifdef _WIN32
    {
        wchar_t buf[MAX_PATH * 4];
        DWORD n = GetModuleFileNameW(nullptr, buf, DWORD(std::size(buf)));
        g_self = narrow(std::wstring(buf, n));
    }
#endif
    g_work = fs::absolute(fs::u8path(argv[1]), ec);
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);

    const std::pair<const char*, void (*)()> tests[] = {
        {"sha256", test_sha256},
        {"glob", test_glob},
        {"pe_detection", test_pe_detection},
        {"pkcs7", test_pkcs7},
        {"scripts_and_cabinets", test_scripts_and_cabinets},
        {"plan", test_plan},
        {"config", test_config},
        {"jsign_arguments", test_jsign_arguments},
        {"signtool_arguments", test_signtool_arguments},
        {"command_arguments", test_command_arguments},
        {"tools_found", test_tools_found},
        {"environment_of_child", test_environment_of_child},
        {"stage", test_stage},
        {"cabinet_rows", test_cabinet_rows},
    };
    for (auto& [name, fn] : tests) {
        int before = g_failures;
        try {
            fn();
        } catch (const FatalError& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.diag.message.c_str());
        } catch (const std::exception& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.what());
        }
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
