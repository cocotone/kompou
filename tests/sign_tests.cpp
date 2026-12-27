// Unit tests of code signing (src/sign): what is signed and why (PE headers, script signature blocks,
// include/exclude, duplicates), signing.json, the arguments and environment each signing tool gets
// (with a recording runner instead of the real tools: nothing connects to a signing service), the
// masking of secrets, and the staging folder. Real processes are this executable started again with
// --print-env, --exit or --fake-sign, so no signing tool is needed. macOS: Mach-O files, bundles and .pkg
// archives made here (signatures as their headers carry them), and the arguments of rcodesign, quill and
// codesign/productsign/notarytool.
//
//   kompou_sign_tests <work dir>
#include "core/Process.h"
#include "core/Text.h"
#include "ir/Model.h"
#include "msi/Tables.h"
#include "msi/Writer.h"
#include "sign/Config.h"
#include "sign/Detect.h"
#include "sign/Glob.h"
#include "sign/Package.h"
#include "sign/Plan.h"
#include "sign/Secrets.h"
#include "sign/Sha256.h"
#include "sign/Signer.h"
#include "sign/Stage.h"

// The .pkg writer and its staging: only in a kompou built with KOMPOU_MACOS_TARGETS.
#if KOMPOU_MACOS_TARGETS
#include "core/Compress.h"
#include "pkg/Bom.h"
#include "pkg/Lower.h"
#include "sign/MacStage.h"
#endif

// The signing of an .rpm: only in a kompou built with KOMPOU_LINUX_TARGETS.
#if KOMPOU_LINUX_TARGETS
#include "linuxpkg/RpmHeader.h"
#include "sign/RpmPackage.h"
#endif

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
#include <tuple>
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
#ifdef _WIN32
    // A real PE file: this test executable.
    auto real = inspectPe(g_self);
    CHECK(real.isPe);
    CHECK(!real.kernelMode);
#endif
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
    std::function<void(const Invocation&, ProcessResult&)> onCall;  // sees each run while it happens (files the tool reads)
    Runner runner() {
        return [this](const Invocation& i) {
            calls.push_back(i);
            ProcessResult r;
            r.exitCode = exitCodes.empty() ? 0 : exitCodes.front();
            if (!exitCodes.empty()) exitCodes.erase(exitCodes.begin());
            r.output = "tool output with secret s3cr3t-value";
            if (onCall) onCall(i, r);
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
        // What comes from the definition or the files is passed on as it is: only signing.json reads the environment.
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        setEnv("KOMPOU_T_QUOTED", "first\"second");
        auto s = signer(R"({"signer": "command",
            "command": { "sign": ["mysign", "--desc", "{description}", "--url", "{url}", "--key", "{env:KOMPOU_T_QUOTED}", "{file}"] },
            "timestamp": "none"})", rec, secrets, d, &log);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->sign({"{env:KOMPOU_T_KEY}.exe"}, {Kind::Pe, "{env:KOMPOU_T_KEY} {file}", "{description}", false, false}, d));
        CHECK_EQ(rec.calls.size(), size_t(1));
        CHECK(rec.calls[0].args == (std::vector<std::string>{"--desc", "{env:KOMPOU_T_KEY} {file}", "--url", "{description}", "--key",
                                                             "first\"second", "{env:KOMPOU_T_KEY}.exe"}));
        // A secret with a quote is masked too, although the log shows the arguments quoted.
        CHECK(!log.empty());
        for (auto& line : log) CHECK(line.find("second") == std::string::npos && line.find("key-value") == std::string::npos);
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

    // Links in a staging folder that somebody else made: nothing outside it is read, signed or overwritten (KOMPOU0417).
    write(g_work / "outside/app.exe", before);
    auto refusedWithLink = [&](const fs::path& at, const fs::path& to) {
        auto linked = g_work / "staging-linked";
        std::error_code ec;
        fs::remove_all(linked, ec);
        fs::copy(dir, linked, fs::copy_options::recursive);
        fs::remove_all(linked / at, ec);
        if (fs::is_directory(to)) fs::create_directory_symlink(to, linked / at, ec);
        else fs::create_symlink(to, linked / at, ec);
        if (ec) return true;  // Windows needs a right for symbolic links
        Stage s1;
        Diagnostics dl;
        return !readStage(linked.u8string(), s1, dl) && hasCode(dl, "KOMPOU0417");
    };
    for (auto& e : back.entries) {
        if (e.action != Action::Sign) continue;
        auto staged = fs::u8path(e.staged);
        CHECK(refusedWithLink(staged, g_work / "outside/app.exe"));
        CHECK(refusedWithLink(*staged.begin(), g_work / "outside"));
    }
    CHECK(refusedWithLink(kStageFile, dir / kStageFile));
    {
        // A copy of an entry that is not signed would put a file of the plan's choice into the package.
        auto edited = g_work / "staging-edited";
        fs::copy(dir, edited, fs::copy_options::recursive);
        std::string json = read((edited / kStageFile).u8string());
        auto at = json.find('"', json.find(':', json.find("\"duplicateOf\"")));
        CHECK(at != std::string::npos);
        json.insert(at + 1, "no-such-entry-");
        write(edited / kStageFile, json);
        Stage s1;
        Diagnostics de;
        CHECK(!readStage(edited.u8string(), s1, de));
        CHECK(hasCode(de, "KOMPOU0417"));
    }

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

// A package that somebody else built names its external cabinets: they are files in its folder, or signing stops.
void test_cabinet_names() {
    auto dir = g_work / "cabinet-names";
    auto outside = write(dir / "outside.cab", "x");
    auto packageWith = [&](const std::string& cabinet) {
        msi::Database db;
        db.table("Media").add({{"DiskId", 1}, {"LastSequence", 1}, {"Cabinet", cabinet}});
        auto path = (dir / "package" / "unit.msi").u8string();
        fs::create_directories(dir / "package");
        Diagnostics d;
        msi::writeDatabase(db, path, d);
        dump(d);
        return path;
    };
    auto code = [&](const std::string& cabinet) {
        try {
            packageCabinets(packageWith(cabinet));
        } catch (const FatalError& e) {
            return e.diag.code;
        }
        return std::string();
    };
    write(dir / "package/beside.cab", "x");
    CHECK_EQ(code("beside.cab"), std::string());
    CHECK_EQ(packageCabinets(packageWith("beside.cab")).size(), size_t(1));
    for (std::string name : {std::string("../outside.cab"), std::string("..\\outside.cab"), outside, std::string("C:\\outside.cab"),
                             std::string("\\\\server\\share\\outside.cab")})
        CHECK_EQ(code(name), std::string("KOMPOU0427"));
    std::error_code ec;
    fs::create_symlink(fs::u8path(outside), dir / "package/link.cab", ec);
    if (!ec) CHECK_EQ(code("link.cab"), std::string("KOMPOU0427"));
}

// ---- macOS: Mach-O files, bundles, .pkg archives

void putBe32(std::string& b, size_t o, uint32_t v) {
    for (size_t i = 0; i < 4; ++i) b[o + i] = char((v >> (24 - 8 * i)) & 0xFF);
}

/// A code signature: a SuperBlob with a CodeDirectory, the entitlements (an XML property list) unless empty, and a CMS
/// wrapper (empty for ad hoc).
std::string superBlob(AppleSignature sig, const std::string& entitlements = {}) {
    const std::string cms =
        sig == AppleSignature::Certificate ? pkcs7({certificate(7, "Apple", "Developer ID Application: Test")}, "Apple", 7) : "";
    struct Blob {
        uint32_t slot, magic;
        std::string data;
    };
    std::vector<Blob> blobs = {{0, 0xFADE0C02, std::string(4, '\0')}};  // the CodeDirectory
    if (!entitlements.empty()) blobs.push_back({5, 0xFADE7171, entitlements});
    blobs.push_back({0x10000, 0xFADE0B01, cms});  // the CMS signature
    std::string b(12 + 8 * blobs.size(), '\0');
    for (size_t i = 0; i < blobs.size(); ++i) {
        putBe32(b, 12 + 8 * i, blobs[i].slot);
        putBe32(b, 16 + 8 * i, uint32_t(b.size()));
        std::string header(8, '\0');
        putBe32(header, 0, blobs[i].magic);
        putBe32(header, 4, 8 + uint32_t(blobs[i].data.size()));
        b += header + blobs[i].data;
    }
    putBe32(b, 0, 0xFADE0CC0);  // SuperBlob
    putBe32(b, 4, uint32_t(b.size()));
    putBe32(b, 8, uint32_t(blobs.size()));
    return b;
}

/// The property list of entitlements with these keys.
std::string entitlements(const std::vector<std::string>& keys) {
    std::string out = "<?xml version=\"1.0\" encoding=\"UTF-8\"?><plist version=\"1.0\"><dict>";
    for (auto& k : keys) out += "<key>" + k + "</key><true/>";
    return out + "</dict></plist>";
}

/// A disk image: data, the code signature unless `sig` is None, and the koly trailer that points to it
/// (offset at 296, size at 304).
std::string makeDmg(AppleSignature sig) {
    std::string b(1024, 'd');
    std::string koly(512, '\0');
    koly.replace(0, 4, "koly");
    if (sig != AppleSignature::None) {
        std::string blob = superBlob(sig);
        putBe32(koly, 300, uint32_t(b.size()));
        putBe32(koly, 308, uint32_t(blob.size()));
        b += blob;
    }
    return b + koly;
}

/// A thin 64-bit Mach-O (little-endian, MH_BUNDLE) of 0x1000 bytes with an LC_UUID and, unless `sig` is
/// None, an LC_CODE_SIGNATURE with superBlob(sig, entitlements).
std::string makeMachO(AppleSignature sig, char fill = 0, const std::string& entitlements = {}) {
    std::string b(0x1000, fill);
    b.replace(0, 0x100, std::string(0x100, '\0'));
    const bool signedCode = sig != AppleSignature::None;
    put32(b, 0, 0xFEEDFACF);
    put32(b, 4, 0x01000007);  // x86_64
    put32(b, 12, 8);          // MH_BUNDLE
    put32(b, 16, signedCode ? 2 : 1);
    put32(b, 20, signedCode ? 40 : 24);
    put32(b, 32, 0x1B);  // LC_UUID
    put32(b, 36, 24);
    if (!signedCode) return b;
    const uint32_t off = 0x800;
    const std::string blob = superBlob(sig, entitlements);
    put32(b, 56, 0x1D);  // LC_CODE_SIGNATURE
    put32(b, 60, 16);
    put32(b, 64, off);
    put32(b, 68, uint32_t(blob.size()));
    b.replace(off, blob.size(), blob);
    return b;
}

/// A universal file of the given slices.
std::string makeFat(const std::vector<std::string>& slices) {
    std::string b(0x1000, '\0');
    putBe32(b, 0, 0xCAFEBABE);
    putBe32(b, 4, uint32_t(slices.size()));
    for (size_t i = 0; i < slices.size(); ++i) {
        size_t e = 8 + 20 * i;
        putBe32(b, e, i == 0 ? 0x01000007 : 0x0100000C);  // x86_64, arm64
        putBe32(b, e + 8, uint32_t(b.size()));
        putBe32(b, e + 12, uint32_t(slices[i].size()));
        putBe32(b, e + 16, 12);
        b += slices[i];
    }
    return b;
}

#if KOMPOU_MACOS_TARGETS
/// A xar archive with this table of contents and no heap.
std::string makeXar(const std::string& toc) {
    std::string z = zlibCompress(toc);
    std::string h(28, '\0');
    h.replace(0, 4, "xar!");
    putBe32(h, 4, (28u << 16) | 1);
    putBe32(h, 12, uint32_t(z.size()));
    putBe32(h, 20, uint32_t(toc.size()));
    putBe32(h, 24, 1);  // SHA-1
    return h + z;
}

const std::string kSignedToc = "<xar><toc><signature style=\"RSA\"><offset>20</offset><size>256</size></signature></toc></xar>";
#endif

std::string plist(const std::string& executable) {
    return "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<plist version=\"1.0\">\n<dict>\n  <key>CFBundleExecutable</key>\n  <string> " +
           executable + " </string>\n</dict>\n</plist>\n";
}

void test_apple_detection() {
    using AS = AppleSignature;
    auto dir = g_work / "apple";
    auto none = write(dir / "none", makeMachO(AS::None));
    auto adhoc = write(dir / "adhoc", makeMachO(AS::AdHoc));
    auto cert = write(dir / "cert", makeMachO(AS::Certificate));
    auto m = inspectMachO(none);
    CHECK(m.isMachO);
    CHECK_EQ(m.slices, size_t(1));
    CHECK(m.signature == AS::None);
    CHECK(inspectMachO(adhoc).signature == AS::AdHoc);
    CHECK(inspectMachO(cert).signature == AS::Certificate);
    CHECK(!hasSignature(none, Kind::MachO, true));
    CHECK(!hasSignature(adhoc, Kind::MachO));  // ad hoc counts only when asked
    CHECK(hasSignature(adhoc, Kind::MachO, true));
    CHECK(hasSignature(cert, Kind::MachO));

    // Universal files: the weakest slice.
    m = inspectMachO(write(dir / "fat", makeFat({makeMachO(AS::Certificate), makeMachO(AS::Certificate)})));
    CHECK(m.isMachO);
    CHECK_EQ(m.slices, size_t(2));
    CHECK(m.signature == AS::Certificate);
    CHECK(inspectMachO(write(dir / "mixed", makeFat({makeMachO(AS::Certificate), makeMachO(AS::AdHoc)}))).signature == AS::AdHoc);
    // Entitlements: the keys of every slice; the code of a bundle by its path, without links to it.
    const std::string audio = "com.apple.security.device.audio-input", jit = "com.apple.security.cs.allow-jit";
    CHECK(inspectMachO(adhoc).entitlements.empty());
    auto entitled = write(dir / "entitled", makeFat({makeMachO(AS::AdHoc, 0, entitlements({audio})), makeMachO(AS::Certificate, 0, entitlements({jit}))}));
    CHECK(inspectMachO(entitled).entitlements == std::set<std::string>({audio, jit}));
    CHECK_EQ(entitlementsOf(entitled, Kind::MachO).count(""), size_t(1));
    CHECK(entitlementsOf(adhoc, Kind::MachO).empty());
    write(dir / "App.app/Contents/MacOS/App", makeMachO(AS::AdHoc));
    write(dir / "App.app/Contents/Helpers/tool", makeMachO(AS::AdHoc, 0, entitlements({audio})));
    auto inApp = entitlementsOf((dir / "App.app").u8string(), Kind::Bundle);
    CHECK(inApp.size() == 1 && inApp.count("Contents/Helpers/tool"));
    // A length past the end of the signature.
    std::string broken = makeMachO(AS::AdHoc, 0, entitlements({audio}));
    auto magic = broken.find("\xFA\xDE\x71\x71");
    CHECK(magic != std::string::npos);
    putBe32(broken, magic + 4, 0x7FFFFFFF);
    CHECK(inspectMachO(write(dir / "broken", broken)).entitlements.empty());
    // Not Mach-O: a Java class (same magic, its version where the number of slices would be), a slice past the
    // end, a truncated header, a PE file, text, a missing file.
    std::string java = std::string("\xCA\xFE\xBA\xBE\x00\x00\x00\x34", 8) + std::string(64, '\0');
    CHECK(!inspectMachO(write(dir / "A.class", java)).isMachO);
    auto fat = makeFat({makeMachO(AS::None), makeMachO(AS::None)});
    CHECK(!inspectMachO(write(dir / "cut-fat", fat.substr(0, fat.size() - 16))).isMachO);
    CHECK(!inspectMachO(write(dir / "cut", makeMachO(AS::None).substr(0, 40))).isMachO);
    CHECK(!inspectMachO(write(dir / "app.exe", makePe())).isMachO);
    CHECK(!inspectMachO(write(dir / "readme.txt", "hello")).isMachO);
    CHECK(!inspectMachO((dir / "missing").u8string()).isMachO);

    // The main executable of a bundle.
    std::vector<std::string> files = {"Contents/Info.plist", "Contents/MacOS/Synth", "Contents/MacOS/helper", "Contents/Resources/a"};
    CHECK_EQ(bundleExecutable(plist("Synth"), files), std::string("Contents/MacOS/Synth"));
    CHECK_EQ(bundleExecutable("<plist/>", files), std::string());  // two candidates and no CFBundleExecutable
    CHECK_EQ(bundleExecutable("<plist/>", {"Contents/MacOS/Only"}), std::string("Contents/MacOS/Only"));
    CHECK_EQ(bundleExecutable(plist("Gone"), {"Contents/MacOS/Synth"}), std::string("Contents/MacOS/Synth"));
    CHECK_EQ(bundleExecutable(plist("Synth"), {"Contents/MacOS/sub/Synth"}), std::string());

    // Bundles: CodeResources and the signature of the main executable.
    auto b = dir / "Synth.vst3";
    write(b / "Contents/Info.plist", plist("Synth"));
    write(b / "Contents/MacOS/Synth", makeMachO(AS::Certificate));
    CHECK(bundleSignature(b.u8string()) == AS::None);
    write(b / "Contents/_CodeSignature/CodeResources", "<plist/>");
    CHECK(bundleSignature(b.u8string()) == AS::Certificate);
    CHECK(hasSignature(b.u8string(), Kind::Bundle));
    write(b / "Contents/MacOS/Synth", makeMachO(AS::AdHoc));
    CHECK(bundleSignature(b.u8string()) == AS::AdHoc);
    CHECK(!hasSignature(b.u8string(), Kind::Bundle));
    CHECK(hasSignature(b.u8string(), Kind::Bundle, true));
    auto r = dir / "Data.bundle";  // resources only
    write(r / "Contents/Info.plist", "<plist/>");
    write(r / "Contents/_CodeSignature/CodeResources", "<plist/>");
    CHECK(bundleSignature(r.u8string()) == AS::AdHoc);

#if KOMPOU_MACOS_TARGETS
    // .pkg: a <signature> in the table of contents (the archive is compressed with the macOS targets' zlib).
    auto unsignedPkg = write(dir / "unsigned.pkg", makeXar("<xar><toc><checksum style=\"sha1\"/></toc></xar>"));
    auto signedPkg = write(dir / "signed.pkg", makeXar(kSignedToc));
    CHECK(!pkgHasSignature(unsignedPkg));
    CHECK(pkgHasSignature(signedPkg));
    CHECK(pkgHasSignature(write(dir / "cms.pkg", makeXar("<xar><toc><x-signature style=\"CMS\"/></toc></xar>"))));
    CHECK(hasSignature(signedPkg, Kind::Pkg));
    CHECK(!hasSignature(unsignedPkg, Kind::Pkg));
    CHECK(!pkgHasSignature(write(dir / "broken.pkg", makeXar(kSignedToc).substr(0, 40))));
    CHECK(!pkgHasSignature(write(dir / "text.pkg", "not a xar archive at all, but long enough")));
#endif

    // .dmg: the code signature that the koly trailer points to.
    auto unsignedDmg = write(dir / "unsigned.dmg", makeDmg(AS::None));
    auto adhocDmg = write(dir / "adhoc.dmg", makeDmg(AS::AdHoc));
    auto signedDmg = write(dir / "signed.dmg", makeDmg(AS::Certificate));
    CHECK(dmgSignature(unsignedDmg) == AS::None);
    CHECK(dmgSignature(adhocDmg) == AS::AdHoc);
    CHECK(dmgSignature(signedDmg) == AS::Certificate);
    CHECK(hasSignature(signedDmg, Kind::Dmg) && !hasSignature(adhocDmg, Kind::Dmg) && hasSignature(adhocDmg, Kind::Dmg, true));
    std::string pastEnd = makeDmg(AS::Certificate);
    putBe32(pastEnd, pastEnd.size() - 512 + 308, 0x100000);
    CHECK(dmgSignature(write(dir / "past-end.dmg", pastEnd)) == AS::None);
    CHECK(dmgSignature(write(dir / "short.dmg", "koly")) == AS::None);
    CHECK(dmgSignature(write(dir / "not-a-dmg.pkg", std::string(1024, 'x'))) == AS::None);

    CHECK(isAppleKind(Kind::MachO) && isAppleKind(Kind::Bundle) && isAppleKind(Kind::Pkg) && isAppleKind(Kind::Dmg));
    CHECK_EQ(std::string(kindName(Kind::Dmg)), std::string("dmg"));
    CHECK(!isAppleKind(Kind::Pe) && !isAppleKind(Kind::Msi));
    CHECK_EQ(std::string(kindName(Kind::Bundle)), std::string("bundle"));
}

bool hasMessage(const Diagnostics& d, const std::string& code, const std::string& text) {
    for (auto& x : d.items)
        if (x.code == code && x.message.find(text) != std::string::npos) return true;
    return false;
}

const std::string kAppId = R"("developerIdApplication": { "type": "pkcs12", "file": "app.p12", "passwordEnv": "KOMPOU_T_APP" })";
const std::string kInstallerId = R"("developerIdInstaller": { "type": "pkcs12", "file": "installer.p12", "passwordEnv": "KOMPOU_T_INST" })";
const std::string kNotary = R"("notarization": { "issuer": "ISS", "keyId": "KID", "keyFile": "AuthKey_KID.p8", "maxWaitSeconds": 900 })";
const std::string kKeychainIds =
    R"J("developerIdApplication": { "type": "keychain", "identity": "Developer ID Application: T (TEAM)", "keychain": "build.keychain" },
       "developerIdInstaller": { "type": "keychain", "identity": "Developer ID Installer: T (TEAM)" })J";

void test_apple_config() {
    Config c;
    Diagnostics d;
    CHECK(loadConfig(writeConfig("mac-full.json", R"({"signer": "rcodesign", "rcodesign": { "path": "tools/rcodesign" }, )" + kAppId + ", " +
                                                      kInstallerId + ", " + kNotary + "}"),
                     c, d));
    dump(d);
    CHECK(c.signer == SignerType::Rcodesign && isAppleSigner(c.signer));
    CHECK(c.developerIdApplication.present && c.developerIdInstaller.present && c.notarization.present);
    CHECK(fs::u8path(c.developerIdApplication.file).is_absolute());  // relative to signing.json
    CHECK_EQ(c.developerIdInstaller.passwordEnv, std::string("KOMPOU_T_INST"));
    CHECK_EQ(c.notarization.issuer, std::string("ISS"));
    CHECK_EQ(c.notarization.maxWaitSeconds, 900);
    CHECK(fs::u8path(c.notarization.keyFile).is_absolute());
    CHECK(!c.rcodesign.empty());
    CHECK(c.timestamp.urls.empty() && !c.timestamp.none);  // Apple's timestamp server

    // Ad hoc: the signer alone.
    Config a;
    Diagnostics da;
    CHECK(loadConfig(writeConfig("mac-adhoc.json", R"({"signer": "rcodesign"})"), a, da));
    dump(da);
    CHECK(!a.developerIdApplication.present && !a.notarization.present);

    Config k;
    Diagnostics dk;
    CHECK(loadConfig(writeConfig("mac-keychain.json", R"({"signer": "apple", )" + kKeychainIds +
                                                          R"(, "notarization": { "keychainProfile": "kompou" }})"),
                     k, dk));
    dump(dk);
    CHECK_EQ(k.developerIdApplication.identity, std::string("Developer ID Application: T (TEAM)"));
    CHECK(fs::u8path(k.developerIdApplication.keychain).is_absolute());
    CHECK_EQ(k.notarization.keychainProfile, std::string("kompou"));
    CHECK_EQ(k.notarization.maxWaitSeconds, 1800);

    auto expect = [](const std::string& file, const std::string& json, const std::string& text) {
        Diagnostics x;
        Config cc;
        loadConfig(writeConfig(file, json), cc, x);
        if (!hasMessage(x, "KOMPOU0403", text)) {
            std::fprintf(stderr, "  %s: expected KOMPOU0403 \"%s\"\n", file.c_str(), text.c_str());
            dump(x);
        }
        CHECK(hasMessage(x, "KOMPOU0403", text));
    };
    const std::string jsign = R"("signer": "jsign", "jsign": { "jar": "j.jar" },
        "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X" }, "timestamp": "none")";
    const std::string rc = R"("signer": "rcodesign", )";
    expect("mac-jsign-id.json", "{" + jsign + ", " + kAppId + "}", "does not use \"developerIdApplication\"");
    expect("mac-jsign-notary.json", "{" + jsign + ", " + kNotary + "}", "does not notarize");
    expect("mac-keystore.json", "{" + rc + R"("keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "X" }})",
           "does not use \"keystore\"");
    expect("mac-tool-key.json", R"({"signer": "quill", "rcodesign": { "path": "rcodesign" }})", "is for \"signer\": \"rcodesign\"");
    expect("mac-apple-p12.json", R"({"signer": "apple", )" + kAppId + "}", "takes identities from a keychain");
    expect("mac-rc-keychain.json", "{" + rc + R"("developerIdApplication": { "type": "keychain", "identity": "X" }})",
           "reads the certificate from a .p12 file");
    expect("mac-notype.json", "{" + rc + R"("developerIdApplication": { "file": "a.p12" }})", "has no \"type\"");
    expect("mac-quill-installer.json", R"({"signer": "quill", )" + kAppId + ", " + kInstallerId + "}", "quill does not sign installer packages");
    expect("mac-quill-notary.json", R"({"signer": "quill", )" + kAppId + ", " + kNotary + "}", "quill cannot notarize");
    expect("mac-notary-one.json", "{" + rc + kAppId + ", " + kNotary + "}", "needs both Developer ID certificates");
    expect("mac-notary-tsnone.json", "{" + rc + kAppId + ", " + kInstallerId + ", " + kNotary + R"(, "timestamp": "none"})",
           "needs timestamps");
    expect("mac-notary-profile.json", "{" + rc + kAppId + ", " + kInstallerId + R"(, "notarization": { "keychainProfile": "p" }})",
           "is for the apple signer");
    expect("mac-notary-both.json", R"({"signer": "apple", )" + kKeychainIds + R"(, "notarization": { "keychainProfile": "p", "issuer": "I" }})",
           "not both");
    expect("mac-notary-wait.json",
           "{" + rc + kAppId + ", " + kInstallerId + R"(, "notarization": { "issuer": "I", "keyId": "K", "keyFile": "k.p8", "maxWaitSeconds": 5 }})",
           "expected a whole number from 60 to 86400");

    // Which signer signs which kind (KOMPOU0421).
    Config s;
    s.signer = SignerType::Jsign;
    CHECK(unsupportedKind(s, Kind::Pe).empty() && !unsupportedKind(s, Kind::MachO).empty() && !unsupportedKind(s, Kind::Pkg).empty());
    s.signer = SignerType::Signtool;
    CHECK(unsupportedKind(s, Kind::Msi).empty() && !unsupportedKind(s, Kind::Bundle).empty());
    s.signer = SignerType::Rcodesign;
    CHECK(unsupportedKind(s, Kind::MachO).empty() && unsupportedKind(s, Kind::Bundle).empty() && unsupportedKind(s, Kind::Pkg).empty());
    CHECK(!unsupportedKind(s, Kind::Pe).empty() && !unsupportedKind(s, Kind::Script).empty());
    s.signer = SignerType::Apple;
    CHECK(unsupportedKind(s, Kind::Pkg).empty() && !unsupportedKind(s, Kind::Msi).empty());
    s.signer = SignerType::Quill;
    CHECK(unsupportedKind(s, Kind::MachO).empty() && !unsupportedKind(s, Kind::Pe).empty());
    CHECK(unsupportedKind(s, Kind::Bundle).find("Mach-O files only") != std::string::npos);
    CHECK(!unsupportedKind(s, Kind::Pkg).empty());
    CHECK(unsupportedKind(s, Kind::Dmg).find("disk images") != std::string::npos);
    s.signer = SignerType::Rcodesign;
    CHECK(unsupportedKind(s, Kind::Dmg).empty());
    s.signer = SignerType::Jsign;
    CHECK(!unsupportedKind(s, Kind::Dmg).empty());
    s.signer = SignerType::Command;
    for (auto kind : {Kind::Pe, Kind::Script, Kind::Msi, Kind::Cab, Kind::MachO, Kind::Bundle, Kind::Pkg, Kind::Dmg})
        CHECK(unsupportedKind(s, kind).empty());
}

/// The value after `flag` in `args`, or "".
std::string after(const std::vector<std::string>& args, const std::string& flag) {
    auto it = std::find(args.begin(), args.end(), flag);
    return it == args.end() || it + 1 == args.end() ? std::string() : *(it + 1);
}

bool diagnosticsContain(const Diagnostics& d, const std::string& text) {
    for (auto& x : d.items)
        if (x.message.find(text) != std::string::npos || x.fix.find(text) != std::string::npos) return true;
    return false;
}

void test_gpg_config() {
    Config c;
    Diagnostics d;
    CHECK(loadConfig(writeConfig("gpg.json", R"({"signer": "gpg", "gpg": { "key": "ABCD", "homedir": "ring", "passphraseEnv": "KOMPOU_T_GPG" }})"), c, d));
    dump(d);
    CHECK(c.signer == SignerType::Gpg && !isAppleSigner(c.signer));
    CHECK(c.gpg.key == "ABCD" && c.gpg.passphraseEnv == "KOMPOU_T_GPG" && fs::u8path(c.gpg.homedir).is_absolute());
    auto expect = [](const std::string& json, const std::string& code, const std::string& text) {
        Diagnostics x;
        Config cc;
        CHECK(!loadConfig(writeConfig("gpg-bad.json", json), cc, x));
        if (!hasMessage(x, code, text)) dump(x);
        CHECK(hasMessage(x, code, text));
    };
    expect(R"({"signer": "gpg"})", "KOMPOU0403", "needs \"gpg\"");
    expect(R"({"signer": "gpg", "gpg": {}})", "KOMPOU0403", "'key' is required");
    expect(R"({"signer": "gpg", "gpg": { "key": "A", "passphrase": "x" }})", "KOMPOU0402", "would put a secret");
    expect(R"({"signer": "gpg", "gpg": { "key": "A" }, "timestamp": "none"})", "KOMPOU0403", "does not use \"timestamp\"");
    expect(R"({"signer": "gpg", "gpg": { "key": "A" }, "keystore": { "type": "pkcs12", "file": "a", "passwordEnv": "X" }})", "KOMPOU0403",
           "does not use \"keystore\"");
    expect(R"({"signer": "rcodesign", "gpg": { "key": "A" }})", "KOMPOU0403", "is for \"signer\": \"gpg\"");

    CHECK(unsupportedKind(c, Kind::Rpm).empty());
    for (auto kind : {Kind::Pe, Kind::Script, Kind::Msi, Kind::Cab, Kind::MachO, Kind::Bundle, Kind::Pkg, Kind::Dmg}) CHECK(!unsupportedKind(c, kind).empty());
    for (auto type : {SignerType::Jsign, SignerType::Signtool, SignerType::Rcodesign, SignerType::Quill, SignerType::Apple}) {
        c.signer = type;
        CHECK(!unsupportedKind(c, Kind::Rpm).empty());
    }
    c.signer = SignerType::Command;
    CHECK(unsupportedKind(c, Kind::Rpm).empty());
}

void test_gpg_arguments() {
    setEnv("KOMPOU_T_GPG", "s3cr3t-value");
    Recorder rec;
    Secrets secrets;
    Diagnostics d;
    std::vector<std::string> log;
    auto s = signer(R"({"signer": "gpg", "gpg": { "key": "AB CD", "homedir": "ring", "passphraseEnv": "KOMPOU_T_GPG" }})", rec, secrets, d, &log);
    dump(d);
    CHECK(s != nullptr);
    if (!s) return;
    std::string passphraseFile, inFile;
    rec.onCall = [&](const Invocation& i, ProcessResult&) {
        passphraseFile = after(i.args, "--passphrase-file");
        inFile = read(passphraseFile);
    };
    CHECK(s->signDetached("header", "header.sig", d));
    CHECK_EQ(rec.calls.size(), size_t(1));
    auto& a = rec.calls[0].args;
    CHECK_EQ(rec.calls[0].exe, std::string("gpg"));
    CHECK(contains(a, "--batch") && contains(a, "--no-armor"));
    CHECK(fs::u8path(after(a, "--homedir")).is_absolute());
    CHECK(after(a, "--pinentry-mode") == "loopback" && after(a, "--local-user") == "AB CD" && after(a, "--output") == "header.sig");
    CHECK(after(a, "--detach-sign") == "header" && a.back() == "header");
    CHECK_EQ(inFile, std::string("s3cr3t-value"));                     // in a file while gpg runs,
    CHECK(!passphraseFile.empty() && !fs::exists(fs::u8path(passphraseFile)));  // which is gone afterwards
    CHECK(!anyContains(a, "s3cr3t-value") && !anyContains(log, "s3cr3t-value"));

    // gpg fails: its output is shown, without the secret.
    rec.exitCodes = {2};
    CHECK(!s->signDetached("header", "header.sig", d));
    CHECK(hasCode(d, "KOMPOU0409") && !diagnosticsContain(d, "s3cr3t-value"));
    // Nothing else is signed with it, and the other signers make no detached signatures.
    Diagnostics other;
    CHECK(!s->sign({"a.exe"}, {Kind::Pe, "", "", false, false}, other) && hasCode(other, "KOMPOU0421"));

    // Without passphraseEnv: gpg-agent.
    Recorder agent;
    auto plain = signer(R"({"signer": "gpg", "gpg": { "key": "AB" }})", agent, secrets, d);
    CHECK(plain && plain->signDetached("header", "header.sig", d));
    CHECK(!agent.calls.empty() && !contains(agent.calls[0].args, "--pinentry-mode") && !contains(agent.calls[0].args, "--homedir"));
    setEnv("KOMPOU_T_GPG", "");
    Diagnostics missing;
    CHECK(!signer(R"({"signer": "gpg", "gpg": { "key": "AB", "passphraseEnv": "KOMPOU_T_GPG" }})", rec, secrets, missing));
    CHECK(hasCode(missing, "KOMPOU0406"));
}

#if KOMPOU_LINUX_TARGETS
/// An OpenPGP signature packet with this start; the rest does not matter to Kompou.
std::string signaturePacket(uint8_t algorithm, uint8_t hash = 8, uint8_t version = 4, uint8_t kind = 0) {
    std::string body = {char(version), char(kind), char(algorithm), char(hash)};
    body.resize(300, 'x');
    return std::string("\x89\x01\x2C", 3) + body;  // the old format, with a length of two bytes
}

void test_rpm_signature_tag() {
    std::string why;
    CHECK(rpmSignatureTag(signaturePacket(1), why) == 268u);
    for (uint8_t algorithm : {17, 19, 22}) CHECK(rpmSignatureTag(signaturePacket(algorithm, 10), why) == 267u);
    // The new format of the packet's header, with one and two bytes of length.
    CHECK(rpmSignatureTag("\xC2\x06" + std::string("\x04\x00\x01\x08xx", 6), why) == 268u);
    CHECK(rpmSignatureTag("\xC2\xC0\x6C" + signaturePacket(1).substr(3), why) == 268u);
    auto refused = [](const std::string& signature, const std::string& text) {
        std::string reason;
        CHECK(!rpmSignatureTag(signature, reason));
        CHECK(reason.find(text) != std::string::npos);
    };
    refused("", "binary form");
    refused("-----BEGIN PGP SIGNATURE-----\n", "binary form");
    refused(signaturePacket(1).substr(0, 200), "binary form");
    refused(signaturePacket(1) + signaturePacket(22), "more than one");
    refused(signaturePacket(1, 8, 5), "version 5");
    refused(signaturePacket(1, 8, 4, 1), "binary file");
    refused(signaturePacket(1, 2), "SHA-256");
    refused(signaturePacket(27), "number 27");
}

void test_rpm_signing() {
    // A small .rpm: the lead, a signature structure with free space as rpmbuild leaves it, a header and a payload.
    linuxpkg::RpmHeader header, first;
    header.string(1000, "unit");
    const auto headerBytes = header.bytes(63);
    first.string(269, "sha1");
    first.string(273, sha256Hex(headerBytes));
    first.int32(1000, {7, 8});
    first.binary(1008, std::string(64, '\0'));
    const auto lead = "\xED\xAB\xEE\xDB" + std::string(92, 'L'), rest = headerBytes + "payload";
    const auto unsignedRpm = lead + first.paddedBytes(62) + rest;
    const auto path = write(g_work / "rpm/unit.rpm", unsignedRpm);

    // Reading a structure and writing it again changes nothing; one that is cut off or has wrong offsets is not read.
    const auto firstBytes = first.bytes(62);
    auto parsed = linuxpkg::RpmHeader::parse(firstBytes, 62);
    CHECK(parsed && parsed->bytes(62) == firstBytes);
    CHECK(!linuxpkg::RpmHeader::parse(firstBytes.substr(0, firstBytes.size() - 1), 62));
    for (size_t at = 0; at < firstBytes.size(); ++at) {
        auto broken = firstBytes;
        broken[at] = char(0xFF);
        linuxpkg::RpmHeader::parse(broken, 62);  // whatever it says: no crash
    }

    Config c;
    Diagnostics d;
    CHECK(loadConfig(writeConfig("gpg-rpm.json", R"({"signer": "gpg", "gpg": { "key": "AB" }})"), c, d));
    Recorder rec;
    Secrets secrets;
    std::string signedBytes, answer = signaturePacket(1);
    rec.onCall = [&](const Invocation& i, ProcessResult&) {
        signedBytes = read(i.args.back());
        write(fs::u8path(after(i.args, "--output")), answer);
    };
    auto s = signer(R"({"signer": "gpg", "gpg": { "key": "AB" }})", rec, secrets, d);
    auto log = [](const std::string&) {};
    CHECK(!rpmHasSignature(path));
    CHECK(s && signRpm(path, *s, c, secrets, d, log));
    dump(d);
    CHECK_EQ(signedBytes, headerBytes);
    CHECK(rpmHasSignature(path));
    auto expected = first;
    expected.remove(1008);
    expected.binary(268, answer);
    CHECK(read(path) == lead + expected.paddedBytes(62) + rest);

    // A second signature, a file that is no .rpm, a damaged one, and a signature that rpm does not read: errors, and the file stays.
    auto fails = [&](const std::string& bytes, const std::string& code) {
        const auto file = write(g_work / "rpm/fails.rpm", bytes);
        Diagnostics x;
        CHECK(!signRpm(file, *s, c, secrets, x, log));
        if (!hasCode(x, code)) dump(x);
        CHECK(hasCode(x, code));
        CHECK(read(file) == bytes);
    };
    if (!s) return;
    fails(read(path), "KOMPOU0421");
    fails("MZ", "KOMPOU0428");
    fails(std::string(500, 'x'), "KOMPOU0428");
    fails(unsignedRpm.substr(0, 150), "KOMPOU0428");
    auto damaged = unsignedRpm;
    damaged[damaged.size() - 8] ^= 1;  // the last byte of the header
    fails(damaged, "KOMPOU0428");
    answer = signaturePacket(1, 2);
    fails(unsignedRpm, "KOMPOU0429");

    // The command signer signs the .rpm itself; one that does not is found out.
    Config command;
    CHECK(loadConfig(writeConfig("rpm-command.json", R"({"signer": "command", "command": { "sign": ["rpmsign", "--addsign", "{file}"] }, "timestamp": "none"})"), command, d));
    Recorder tool;
    auto cs = signer(R"({"signer": "command", "command": { "sign": ["rpmsign", "--addsign", "{file}"] }, "timestamp": "none"})", tool, secrets, d);
    const auto byCommand = write(g_work / "rpm/command.rpm", unsignedRpm);
    Diagnostics unsignedAfter;
    CHECK(cs && !signRpm(byCommand, *cs, command, secrets, unsignedAfter, log) && hasCode(unsignedAfter, "KOMPOU0412"));
    tool.onCall = [&](const Invocation& i, ProcessResult&) { write(fs::u8path(i.args.back()), read(path)); };
    CHECK(cs && signRpm(byCommand, *cs, command, secrets, d, log));
    CHECK(!tool.calls.empty() && tool.calls.back().args == (std::vector<std::string>{"--addsign", byCommand}));
}
#endif

void test_rcodesign_arguments() {
    setEnv("KOMPOU_T_APP", "s3cr3t-value");
    setEnv("KOMPOU_T_INST", "inst-s3cr3t");
    {
        Recorder rec;
        std::vector<std::string> passwordFiles, passwords;  // as rcodesign sees them while it runs
        rec.onCall = [&](const Invocation& i, ProcessResult&) {
            auto f = after(i.args, "--p12-password-file");
            if (f.empty()) return;
            passwordFiles.push_back(f);
            passwords.push_back(read(f));
        };
        Secrets secrets;
        Diagnostics d;
        std::vector<std::string> log;
        auto s = signer(R"({"signer": "rcodesign", )" + kAppId + ", " + kInstallerId + R"(, "timestamp": { "urls": ["http://ts1", "http://ts2"] }})",
                        rec, secrets, d, &log);
        CHECK(s != nullptr);
        dump(d);
        if (!s) return;
        CHECK_EQ(std::string(s->name()), std::string("rcodesign"));
        CHECK(!s->adHoc());
        SignContext ctx;
        ctx.kind = Kind::Bundle;
        CHECK(s->sign({"a/Synth.vst3", "b/Synth.component"}, ctx, d));  // one run per bundle
        dump(d);
        CHECK_EQ(rec.calls.size(), size_t(2));
        auto& a = rec.calls[0].args;
        CHECK_EQ(a[0], std::string("sign"));
        CHECK(endsWith(after(a, "--p12-file"), "app.p12"));
        CHECK_EQ(after(a, "--code-signature-flags"), std::string("runtime"));  // the hardened runtime
        CHECK(!contains(a, "--for-notarization"));
        CHECK_EQ(after(a, "--timestamp-url"), std::string("http://ts1"));
        CHECK_EQ(a.back(), std::string("a/Synth.vst3"));
        CHECK_EQ(rec.calls[1].args.back(), std::string("b/Synth.component"));
        CHECK(!anyContains(a, "s3cr3t"));  // the password is in a file, never on the command line
        CHECK(passwords == (std::vector<std::string>{"s3cr3t-value", "s3cr3t-value"}));
        CHECK(passwordFiles.size() == 2 && passwordFiles[0] != passwordFiles[1]);
        for (auto& f : passwordFiles) {
            CHECK(!fs::exists(fs::u8path(f)));                // removed after the run,
            CHECK(!fs::exists(fs::u8path(f).parent_path()));  // with its folder
        }
        CHECK(!anyContains(log, "s3cr3t"));

        // The .pkg: the installer certificate, no runtime flags. A failing server: the next one.
        rec.calls.clear();
        rec.exitCodes = {1, 1, 1, 1, 0};  // ts1 and its 3 retries
        ctx.kind = Kind::Pkg;
        Diagnostics dp;
        CHECK(s->sign({"out/plugin.pkg"}, ctx, dp));
        dump(dp);
        CHECK_EQ(rec.calls.size(), size_t(5));
        auto& p = rec.calls.back().args;
        CHECK(endsWith(after(p, "--p12-file"), "installer.p12"));
        CHECK(!contains(p, "--code-signature-flags") && !contains(p, "--for-notarization"));
        CHECK_EQ(after(p, "--timestamp-url"), std::string("http://ts2"));
        CHECK_EQ(passwords.back(), std::string("inst-s3cr3t"));

        // The .dmg: the application certificate, no runtime flags.
        rec.calls.clear();
        ctx.kind = Kind::Dmg;
        Diagnostics dd;
        CHECK(s->sign({"out/plugin.dmg"}, ctx, dd));
        dump(dd);
        auto& g = rec.calls.back().args;
        CHECK(endsWith(after(g, "--p12-file"), "app.p12"));
        CHECK(!contains(g, "--code-signature-flags") && !contains(g, "--for-notarization"));
        CHECK_EQ(g.back(), std::string("out/plugin.dmg"));
        CHECK_EQ(passwords.back(), std::string("s3cr3t-value"));

        // Windows files are not rcodesign's.
        ctx.kind = Kind::Pe;
        Diagnostics de;
        CHECK(!s->sign({"app.exe"}, ctx, de));
        CHECK(hasCode(de, "KOMPOU0421"));
    }
    {
        // Notarization: --for-notarization, then the API key and notary-submit --staple.
        Recorder rec;
        std::string keyPath;
        bool keyDirReady = false;
        rec.onCall = [&](const Invocation& i, ProcessResult&) {
            if (i.args[0] != "encode-app-store-connect-api-key") return;
            keyPath = after(i.args, "--output-path");
            keyDirReady = !fs::exists(fs::u8path(keyPath)) && fs::is_directory(fs::u8path(keyPath).parent_path());
            write(fs::u8path(keyPath), "{\"private_key\": \"k\"}");
        };
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "rcodesign", )" + kAppId + ", " + kInstallerId + ", " + kNotary + "}", rec, secrets, d);
        CHECK(s != nullptr);
        dump(d);
        if (!s) return;
        SignContext ctx;
        ctx.kind = Kind::MachO;
        CHECK(s->sign({"bin/tool"}, ctx, d));
        CHECK(contains(rec.calls[0].args, "--for-notarization"));
        CHECK(!contains(rec.calls[0].args, "--code-signature-flags"));
        CHECK(!contains(rec.calls[0].args, "--timestamp-url"));  // Apple's server
        rec.calls.clear();
        CHECK(s->notarize("out/plugin.pkg", d));
        dump(d);
        CHECK_EQ(rec.calls.size(), size_t(2));
        auto& e = rec.calls[0].args;
        CHECK(e.size() == 6 && e[3] == "ISS" && e[4] == "KID" && endsWith(e[5], "AuthKey_KID.p8"));
        CHECK(keyDirReady);  // a folder of its own, the file left for rcodesign to write
        CHECK(rec.calls[1].args == (std::vector<std::string>{"notary-submit", "--api-key-file", keyPath, "--max-wait-seconds", "900", "--staple",
                                                              "out/plugin.pkg"}));
        CHECK(!fs::exists(fs::u8path(keyPath).parent_path()));  // removed with the key
        // Apple rejects it (rcodesign ends with an error): KOMPOU0422, the output masked.
        rec.calls.clear();
        rec.exitCodes = {0, 1};
        Diagnostics dn;
        CHECK(!s->notarize("out/plugin.pkg", dn));
        CHECK(hasCode(dn, "KOMPOU0422"));
        CHECK(!diagnosticsContain(dn, "s3cr3t-value"));
    }
    {
        // Ad hoc: no certificate, no timestamp; a .pkg cannot be signed ad hoc.
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "rcodesign"})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->adHoc());
        SignContext ctx;
        ctx.kind = Kind::MachO;
        CHECK(s->sign({"bin/tool"}, ctx, d));
        CHECK(rec.calls[0].args == (std::vector<std::string>{"sign", "--code-signature-flags", "runtime", "bin/tool"}));
        CHECK_EQ(rec.calls[0].exe, std::string("rcodesign"));
        // rcodesign sets the hardened runtime on the bundle and on what is named in it: the code and the framework inside.
        auto b = g_work / "rcodesign" / "Synth.vst3";
        write(b / "Contents/Info.plist", "<plist/>");
        write(b / "Contents/Helpers/tool", makeMachO(AppleSignature::None));
        write(b / "Contents/Frameworks/Fx.framework/Versions/A/Resources/Info.plist", "<plist/>");
        write(b / "Contents/Frameworks/Fx.framework/Versions/A/Fx", makeMachO(AppleSignature::None));
        ctx.kind = Kind::Bundle;
        CHECK(s->sign({b.u8string()}, ctx, d));
        auto& nested = rec.calls[1].args;
        // With the separator of the system, as rcodesign compares them.
        for (auto path : {"", "Contents/Helpers/tool", "Contents/Frameworks/Fx.framework/Versions/A"}) {
            std::string flags = *path ? fs::path(path).make_preferred().u8string() + ":runtime" : "runtime";
            auto at = std::find(nested.begin(), nested.end(), flags);
            CHECK(at != nested.end() && at != nested.begin() && *(at - 1) == "--code-signature-flags");
        }
        CHECK_EQ(nested.size(), size_t(8));
        // On Windows rcodesign writes '\\', but '/' after a nested bundle. The Resources of the framework is a link in a real one.
        write(b / "Contents/Frameworks/Fx.framework/Resources/Info.plist", "<plist/>");
        write(b / "Contents/Helpers/In.app/Contents/Info.plist", "<plist/>");
        auto paths = [&](const char* inner, char separator) { return rcodesignPaths(b.u8string(), (b / inner).u8string(), separator); };
        using Paths = std::vector<std::string>;
        CHECK(paths("Contents/Helpers/tool", '\\') == (Paths{R"(Contents\Helpers\tool)"}));
        CHECK(paths("Contents/Helpers/In.app", '\\') == (Paths{R"(Contents\Helpers\In.app)"}));
        CHECK(paths("Contents/Helpers/In.app/Contents/Helpers/tool", '\\') ==
              (Paths{R"(Contents\Helpers\In.app\Contents\Helpers\tool)", R"(Contents\Helpers\In.app/Contents\Helpers\tool)"}));
        CHECK(paths("Contents/Frameworks/Fx.framework/Versions/A", '\\') ==
              (Paths{R"(Contents\Frameworks\Fx.framework\Versions\A)", R"(Contents\Frameworks\Fx.framework/Versions\A)"}));
        CHECK(paths("Contents/Frameworks/Fx.framework/Versions/A/Helpers/tool", '\\') ==
              (Paths{R"(Contents\Frameworks\Fx.framework\Versions\A\Helpers\tool)", R"(Contents\Frameworks\Fx.framework/Versions\A/Helpers\tool)"}));
        CHECK(paths("Contents/Frameworks/Fx.framework/Versions/A/Helpers/tool", '/') ==
              (Paths{"Contents/Frameworks/Fx.framework/Versions/A/Helpers/tool"}));
        ctx.kind = Kind::Pkg;
        Diagnostics dp;
        CHECK(!s->sign({"out/plugin.pkg"}, ctx, dp));
        CHECK(hasCode(dp, "KOMPOU0403"));
        // Nor a .dmg: it needs the application certificate.
        ctx.kind = Kind::Dmg;
        Diagnostics dd;
        CHECK(!s->sign({"out/plugin.dmg"}, ctx, dd));
        CHECK(hasMessage(dd, "KOMPOU0403", "Developer ID Application"));
    }
}

void test_quill_and_apple_arguments() {
    setEnv("KOMPOU_T_APP", "s3cr3t-value");
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "quill", )" + kAppId + "}", rec, secrets, d);
        CHECK(s != nullptr);
        dump(d);
        if (!s) return;
        SignContext ctx;
        ctx.kind = Kind::MachO;
        CHECK(s->sign({"bin/tool", "bin/other"}, ctx, d));
        CHECK_EQ(rec.calls.size(), size_t(2));
        CHECK(rec.calls[0].args == (std::vector<std::string>{"sign", "bin/tool"}));
        bool p12 = false, password = false;
        for (auto& [k, v] : rec.calls[0].env) {
            p12 = p12 || (k == "QUILL_SIGN_P12" && endsWith(v, "app.p12"));
            password = password || (k == "QUILL_SIGN_PASSWORD" && v == "s3cr3t-value");
        }
        CHECK(p12 && password);
        ctx.kind = Kind::Bundle;
        Diagnostics db;
        CHECK(!s->sign({"Synth.vst3"}, ctx, db));
        CHECK(hasCode(db, "KOMPOU0421"));
        Diagnostics dn;
        CHECK(!s->notarize("out.pkg", dn));
        CHECK(hasCode(dn, "KOMPOU0421"));
    }
    {
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "quill"})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->adHoc());
        SignContext ctx;
        ctx.kind = Kind::MachO;
        CHECK(s->sign({"bin/tool"}, ctx, d));
        CHECK(rec.calls[0].args == (std::vector<std::string>{"sign", "--ad-hoc", "bin/tool"}));
        CHECK(rec.calls[0].env.empty());
    }
    {
        // apple: codesign from the inside out, productsign into a copy, notarytool and stapler.
        auto b = g_work / "apple-sign" / "Synth.vst3";
        write(b / "Contents/Info.plist", plist("Synth"));
        write(b / "Contents/MacOS/Synth", makeMachO(AppleSignature::None));
        write(b / "Contents/MacOS/helper", makeMachO(AppleSignature::None));
        write(b / "Contents/Frameworks/Core.framework/Contents/Info.plist", plist("Core"));
        write(b / "Contents/Frameworks/Core.framework/Contents/MacOS/Core", makeMachO(AppleSignature::None));
        write(b / "Contents/Resources/readme.txt", "not code");
        auto pkgPath = write(g_work / "apple-sign" / "plugin.pkg", "unsigned");
        Recorder rec;
        std::string status = "Accepted";
        rec.onCall = [&](const Invocation& i, ProcessResult& r) {
            if (i.exe == "productsign") write(fs::u8path(i.args.back()), "signed");
            if (i.args[0] == "notarytool") r.output = "Processing complete\n  id: 1\n  status: " + status + "\n";
        };
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "apple", )" + kKeychainIds + R"(, "notarization": { "issuer": "ISS", "keyId": "KID", "keyFile": "AuthKey.p8" }})",
                        rec, secrets, d);
        CHECK(s != nullptr);
        dump(d);
        if (!s) return;
        SignContext ctx;
        ctx.kind = Kind::Bundle;
        CHECK(s->sign({b.u8string()}, ctx, d));
        dump(d);
        // Core.framework and the helper, then the bundle: the main executables are signed with their bundles.
        CHECK_EQ(rec.calls.size(), size_t(3));
        auto position = [&](const std::string& name) {
            for (size_t i = 0; i < rec.calls.size(); ++i)
                if (fs::u8path(rec.calls[i].args.back()).filename().u8string() == name) return i;
            return size_t(99);
        };
        CHECK(position("Core.framework") < position("Synth.vst3") && position("helper") < position("Synth.vst3"));
        CHECK_EQ(position("Synth.vst3"), size_t(2));
        CHECK_EQ(position("Core"), size_t(99));
        CHECK_EQ(position("Synth"), size_t(99));
        CHECK_EQ(position("readme.txt"), size_t(99));
        auto& c = rec.calls[2].args;
        CHECK_EQ(rec.calls[2].exe, std::string("codesign"));
        CHECK(contains(c, "--force") && after(c, "--sign") == "Developer ID Application: T (TEAM)" && after(c, "--options") == "runtime");
        CHECK(contains(c, "--preserve-metadata=entitlements"));
        CHECK(endsWith(after(c, "--keychain"), "build.keychain"));
        CHECK(contains(c, "--timestamp"));

        rec.calls.clear();
        ctx.kind = Kind::Pkg;
        CHECK(s->sign({pkgPath}, ctx, d));
        dump(d);
        CHECK(rec.calls[0].args == (std::vector<std::string>{"--sign", "Developer ID Installer: T (TEAM)", "--timestamp", pkgPath, pkgPath + ".signed"}));
        CHECK_EQ(read(pkgPath), std::string("signed"));
        CHECK(!fs::exists(fs::u8path(pkgPath + ".signed")));

        // The .dmg: codesign with the application certificate and a timestamp, no hardened runtime.
        rec.calls.clear();
        ctx.kind = Kind::Dmg;
        CHECK(s->sign({"out/plugin.dmg"}, ctx, d));
        dump(d);
        CHECK_EQ(rec.calls.size(), size_t(1));
        CHECK_EQ(rec.calls[0].exe, std::string("codesign"));
        auto& g = rec.calls[0].args;
        CHECK(contains(g, "--force") && after(g, "--sign") == "Developer ID Application: T (TEAM)" && !contains(g, "--options"));
        CHECK(endsWith(after(g, "--keychain"), "build.keychain"));
        CHECK(contains(g, "--timestamp") && g.back() == "out/plugin.dmg");

        rec.calls.clear();
        CHECK(s->notarize(pkgPath, d));
        dump(d);
        CHECK_EQ(rec.calls.size(), size_t(2));
        auto& n = rec.calls[0].args;
        CHECK(n.size() > 6 && n[0] == "notarytool" && n[1] == "submit" && n[2] == pkgPath && contains(n, "--wait"));
        CHECK_EQ(after(n, "--timeout"), std::string("1800s"));
        CHECK(endsWith(after(n, "--key"), "AuthKey.p8") && after(n, "--key-id") == "KID" && after(n, "--issuer") == "ISS");
        CHECK(rec.calls[1].args == (std::vector<std::string>{"stapler", "staple", pkgPath}));
        // notarytool ends with 0 also when Apple rejects the package: the status decides, and nothing is stapled.
        rec.calls.clear();
        status = "Invalid";
        Diagnostics dn;
        CHECK(!s->notarize(pkgPath, dn));
        CHECK(hasCode(dn, "KOMPOU0422"));
        CHECK_EQ(rec.calls.size(), size_t(1));
    }
    {
        // Ad hoc with codesign: "-" and no timestamp; a .pkg needs the installer identity.
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto s = signer(R"({"signer": "apple"})", rec, secrets, d);
        CHECK(s != nullptr);
        if (!s) return;
        CHECK(s->adHoc());
        SignContext ctx;
        ctx.kind = Kind::MachO;
        CHECK(s->sign({"bin/tool"}, ctx, d));
        CHECK(rec.calls.back().args == (std::vector<std::string>{"--force", "--sign", "-", "--options", "runtime", "--preserve-metadata=entitlements", "bin/tool"}));
        ctx.kind = Kind::Pkg;
        Diagnostics dp;
        CHECK(!s->sign({"x.pkg"}, ctx, dp));
        CHECK(hasCode(dp, "KOMPOU0403"));
    }
#ifndef __APPLE__
    {
        // Elsewhere the apple signer is refused when the tools are looked for.
        Config c;
        Diagnostics d;
        CHECK(loadConfig(writeConfig("apple-here.json", R"({"signer": "apple"})"), c, d));
        Secrets secrets;
        SignerOptions o;
        CHECK(makeSigner(c, secrets, o, d) == nullptr);
        CHECK(hasMessage(d, "KOMPOU0407", "runs on macOS only"));
    }
#endif
    {
        // jsign cannot sign Mach-O files; the command signer cannot notarize.
        setEnv("KOMPOU_T_PFX", "s3cr3t-value");
        Recorder rec;
        Secrets secrets;
        Diagnostics d;
        auto j = signer(R"({"signer": "jsign", "jsign": { "jar": "jsign.jar", "java": "java" },
            "keystore": { "type": "pkcs12", "file": "a.pfx", "passwordEnv": "KOMPOU_T_PFX" }, "timestamp": "none"})",
                        rec, secrets, d);
        CHECK(j != nullptr);
        if (!j) return;
        SignContext ctx;
        ctx.kind = Kind::MachO;
        Diagnostics dj;
        CHECK(!j->sign({"bin/tool"}, ctx, dj));
        CHECK(hasCode(dj, "KOMPOU0421"));
        CHECK(rec.calls.empty());
        auto cmd = signer(R"({"signer": "command", "command": { "sign": ["tool", "{file}"] }, "timestamp": "none"})", rec, secrets, d);
        CHECK(cmd != nullptr);
        if (!cmd) return;
        Diagnostics dn;
        CHECK(!cmd->notarize("x.pkg", dn));
        CHECK(hasCode(dn, "KOMPOU0421"));
    }
}

#if KOMPOU_MACOS_TARGETS
/// Signs as far as the headers show what rcodesign with a certificate does: Mach-O files get a CMS signature,
/// bundles CodeResources and signed executables, a .pkg a <signature> in its table of contents.
struct FakeAppleSigner : Signer {
    const char* name() const override { return "fake-apple"; }
    std::vector<std::string> signedFiles;
    std::string entitlements;  // of all code it signs
    bool sign(const std::vector<std::string>& files, const SignContext& ctx, Diagnostics&) override {
        for (auto& f : files) {
            signedFiles.push_back(f);
            if (ctx.kind == Kind::MachO) write(fs::u8path(f), makeMachO(AppleSignature::Certificate, 'x', entitlements));
            if (ctx.kind == Kind::Pkg) write(fs::u8path(f), makeXar(kSignedToc));
            if (ctx.kind == Kind::Dmg) write(fs::u8path(f), makeDmg(AppleSignature::Certificate));
            if (ctx.kind != Kind::Bundle) continue;
            std::error_code ec;
            for (auto& e : fs::directory_iterator(fs::u8path(f) / "Contents" / "MacOS", ec))
                write(e.path(), makeMachO(AppleSignature::Certificate, 'x', entitlements));
            write(fs::u8path(f) / "Contents" / "_CodeSignature" / "CodeResources", "<plist>signed</plist>");
        }
        return true;
    }
};

const pkg::PayloadItem* item(const pkg::ComponentPackage& cp, const std::string& path) {
    for (auto& i : cp.payload)
        if (i.path == path) return &i;
    return nullptr;
}

/// KOMPOU0426: code that had entitlements before Kompou signed it and has them no more.
void test_lost_entitlements() {
    using AS = AppleSignature;
    const std::string audio = "com.apple.security.device.audio-input", jit = "com.apple.security.cs.allow-jit",
                      debug = "com.apple.security.get-task-allow";
    Config c;
    c.signer = SignerType::Command;
    Secrets secrets;
    // Signs an app and a tool that have the entitlements `had`, with a signer that gives `kept` to all code.
    auto sign = [&](const std::string& had, const std::string& kept, Diagnostics& d) {
        auto dir = g_work / "entitlements";
        std::error_code ec;
        fs::remove_all(dir, ec);
        write(dir / "files/App.app/Contents/Info.plist", plist("App"));
        write(dir / "files/App.app/Contents/MacOS/App", makeMachO(AS::AdHoc, 0, had));
        write(dir / "files/App.app/Contents/MacOS/plain", makeMachO(AS::AdHoc));
        write(dir / "files/tool", makeMachO(AS::AdHoc, 0, had));
        Stage st;
        st.dir = dir.u8string();
        st.target = "pkg";
        for (auto& [name, kind] : {std::pair{"App.app", Kind::Bundle}, std::pair{"tool", Kind::MachO}}) {
            PlanEntry e;
            e.kind = kind;
            e.action = Action::Sign;
            e.item.id = e.item.display = name;
            e.staged = std::string("files/") + name;
            st.entries.push_back(e);
        }
        FakeAppleSigner fake;
        fake.entitlements = kept;
        CHECK(signPayload(st, fake, c, secrets, d, [](const std::string&) {}));  // a warning does not stop the build
    };
    Diagnostics lost;
    sign(entitlements({audio, jit, debug}), entitlements({jit}), lost);
    CHECK_EQ(lost.items.size(), size_t(2));
    CHECK(hasMessage(lost, "KOMPOU0426", "App.app/Contents/MacOS/App lost its entitlements when it was signed: " + audio));
    CHECK(hasMessage(lost, "KOMPOU0426", "tool lost its entitlements"));
    CHECK(!hasMessage(lost, "KOMPOU0426", jit));
    CHECK(!hasMessage(lost, "KOMPOU0426", debug));
    Diagnostics kept;
    sign(entitlements({audio}), entitlements({audio}), kept);
    CHECK(kept.items.empty());
    // What Xcode adds for the debugger is not missed.
    Diagnostics debugOnly;
    sign(entitlements({debug}), {}, debugOnly);
    CHECK(debugOnly.items.empty());
}

void test_mac_stage() {
    using AS = AppleSignature;
    auto base = g_work / "mac-src";
    write(base / "payload/Synth.vst3/Contents/Info.plist", plist("Synth"));
    write(base / "payload/Synth.vst3/Contents/MacOS/Synth", makeMachO(AS::AdHoc));  // the linker's signature
    write(base / "payload/Synth.vst3/Contents/_CodeSignature/CodeResources", "<plist>ad hoc</plist>");
    write(base / "payload/Synth.vst3/Contents/Resources/a.txt", "a");
    write(base / "payload/Synth.vst3/Contents/Resources/b.txt", "b");
    write(base / "payload/Vendor.component/Contents/Info.plist", plist("Vendor"));
    write(base / "payload/Vendor.component/Contents/MacOS/Vendor", makeMachO(AS::Certificate));
    write(base / "payload/Vendor.component/Contents/_CodeSignature/CodeResources", "<plist/>");
    write(base / "payload/bin/tool", makeMachO(AS::None));
    write(base / "payload/bin/tool-copy", makeMachO(AS::None));
    write(base / "payload/readme.txt", "readme");
    // Where the system lets a test make symbolic links: one to a folder in the bundle and one outside it.
    write(base / "payload/Synth.vst3/Contents/Resources/Banks/c.txt", "c");
    std::error_code linkError;
    fs::create_directory_symlink("Banks", base / "payload/Synth.vst3/Contents/Resources/Presets", linkError);
    const bool links = !linkError;
    if (links) fs::create_symlink("tool", base / "payload/bin/tool-link");

    // Main: the VST3 (but b.txt, which is in Extras), the tools and the readme; Vendor: the component.
    const std::string vst3 = "/Library/Audio/Plug-Ins/VST3/Synth.vst3";
    const std::string component = "/Library/Audio/Plug-Ins/Components/Vendor.component";
    auto add = [&](pkg::ComponentPackage& cp, const std::string& install, const std::string& src) {
        auto source = (base / fs::u8path(src)).make_preferred().u8string();
        cp.payload.push_back({"." + install, false, 0100644, 0, 0, source, uint64_t(fs::file_size(fs::u8path(source)))});
    };
    pkg::ComponentPackage main, extras, vendor;
    main.identifier = "com.example.main";
    main.fileName = "Main.pkg";
    main.payload.push_back({".", true, 040755, 0, 0, {}, 0});
    for (auto f : {"Contents/Info.plist", "Contents/MacOS/Synth", "Contents/_CodeSignature/CodeResources", "Contents/Resources/a.txt"})
        add(main, vst3 + "/" + f, std::string("payload/Synth.vst3/") + f);
    add(main, "/usr/local/bin/tool", "payload/bin/tool");
    add(main, "/usr/local/bin/tool-copy", "payload/bin/tool-copy");
    if (links) {
        add(main, vst3 + "/Contents/Resources/Banks/c.txt", "payload/Synth.vst3/Contents/Resources/Banks/c.txt");
        for (auto& [install, src, target] : {std::tuple{vst3 + "/Contents/Resources/Presets", "payload/Synth.vst3/Contents/Resources/Presets", "Banks"},
                                             {std::string("/usr/local/bin/tool-link"), "payload/bin/tool-link", "tool"}})
            main.payload.push_back({"." + install, false, pkg::kLinkMode, 0, 0, (base / fs::u8path(src)).make_preferred().u8string(),
                                    std::string(target).size(), target});
    }
    add(main, "/Library/Application Support/Synth/readme.txt", "payload/readme.txt");
    const size_t bundleFileCount = links ? 7 : 5;
    extras.identifier = "com.example.extras";
    extras.fileName = "Extras.pkg";
    add(extras, vst3 + "/Contents/Resources/b.txt", "payload/Synth.vst3/Contents/Resources/b.txt");
    vendor.identifier = "com.example.vendor";
    vendor.fileName = "Vendor.pkg";
    for (auto f : {"Contents/Info.plist", "Contents/MacOS/Vendor", "Contents/_CodeSignature/CodeResources"})
        add(vendor, component + "/" + f, std::string("payload/Vendor.component/") + f);
    pkg::Product product;
    product.packages = {main, extras, vendor};

    ir::Signing policy;  // alreadySigned: "skip"
    Diagnostics d;
    auto plan = makeMacPlan(product, base.u8string(), policy, d);
    dump(d);
    CHECK_EQ(d.count(Severity::Error), size_t(0));
    auto bundle = entry(plan, "payload/Synth.vst3");
    CHECK(bundle && bundle->kind == Kind::Bundle && bundle->action == Action::Sign);
    CHECK(bundle && bundle->reason == "replaces its ad hoc signature");
    CHECK(bundle && bundle->installPath == vst3 && bundle->bundleFiles.size() == bundleFileCount);  // b.txt of Extras too
    auto vendorEntry = entry(plan, "payload/Vendor.component");
    CHECK(vendorEntry && vendorEntry->action == Action::Skip && vendorEntry->reason.find("already signed") != std::string::npos);
    auto tool = entry(plan, "payload/bin/tool");
    auto copy = entry(plan, "payload/bin/tool-copy");
    CHECK(tool && tool->kind == Kind::MachO && tool->action == Action::Sign);
    CHECK(copy && tool && copy->action == Action::Copy && copy->duplicateOf == tool->item.id);
    auto readme = entry(plan, "payload/readme.txt");
    CHECK(readme && readme->action == Action::Skip && readme->reason == "not a Mach-O file or bundle");
    CHECK(!entry(plan, "payload/Synth.vst3/Contents/MacOS/Synth"));  // signed with its bundle
    CHECK(!entry(plan, "payload/bin/tool-link"));                    // what it points to is signed

    // alreadySigned: "replace" signs the vendor's bundle again, "append" cannot (KOMPOU0421); include of a file
    // that is not code (KOMPOU0414); patterns that match nothing (KOMPOU0424).
    ir::Signing replace;
    replace.alreadySigned = "replace";
    Diagnostics dr;
    auto planR = makeMacPlan(product, base.u8string(), replace, dr);
    auto vendorR = entry(planR, "payload/Vendor.component");
    CHECK(vendorR && vendorR->action == Action::Sign && vendorR->replace);
    ir::Signing append;
    append.alreadySigned = "append";
    Diagnostics da;
    makeMacPlan(product, base.u8string(), append, da);
    CHECK(hasCode(da, "KOMPOU0421"));
    ir::Signing patterns;
    patterns.include = {"payload/readme.txt"};
    patterns.exclude = {"payload/Synth.vst3", "nothing/*"};
    Diagnostics dpat;
    auto planP = makeMacPlan(product, base.u8string(), patterns, dpat);
    CHECK(hasCode(dpat, "KOMPOU0414"));
    CHECK(hasMessage(dpat, "KOMPOU0424", "nothing/*"));
    auto excluded = entry(planP, "payload/Synth.vst3");
    CHECK(excluded && excluded->action == Action::Skip);

    // Stage, sign, build from the signed copies.
    ir::Package pkg;
    pkg.baseDir = base.u8string();
    pkg.product.name = "Synth";
    pkg.product.version = "1.0.0";
    auto dir = g_work / "mac-staging";
    Stage st;
    Diagnostics ds;
    CHECK(prepareMacStage(pkg, product, dir.u8string(), false, st, ds));
    dump(ds);
    CHECK_EQ(st.target, std::string("pkg"));
    CHECK(fs::is_regular_file(dir / kStageFile));
    auto stagedBundle = entry(st.entries, "payload/Synth.vst3");
    CHECK(stagedBundle && fs::is_regular_file(dir / fs::u8path(stagedBundle->staged) / "Contents/Resources/b.txt"));
    auto stagedLink = stagedBundle ? dir / fs::u8path(stagedBundle->staged) / "Contents/Resources/Presets" : fs::path();
    if (links) CHECK_EQ(pkg::linkTarget(stagedLink.u8string()), std::string("Banks"));

    auto unsignedProduct = product;
    Diagnostics d0;
    CHECK(!applyMacStage(unsignedProduct, base.u8string(), st, d0));
    CHECK(hasCode(d0, "KOMPOU0419"));

    Config c;
    Diagnostics dc;
    loadConfig(writeConfig("mac-fake.json", R"({"signer": "command", "command": { "sign": ["tool", "{file}"] }, "timestamp": "none"})"), c, dc);
    Secrets secrets;
    FakeAppleSigner fake;
    std::vector<std::string> log;
    Diagnostics dsign;
    CHECK(signPayload(st, fake, c, secrets, dsign, [&](const std::string& l) { log.push_back(l); }));
    dump(dsign);
    CHECK_EQ(fake.signedFiles.size(), size_t(2));  // the bundle and the tool; the copy is copied
    CHECK(anyContains(log, "1 bundle(s)"));
    CHECK(st.payloadSigned && !st.adHoc);
    CHECK(inspectMachO((base / "payload/bin/tool").u8string()).signature == AS::None);  // the input is not changed

    Stage back;
    Diagnostics db;
    CHECK(readStage(dir.u8string(), back, db));
    dump(db);
    CHECK(back.target == "pkg" && back.payloadSigned);
    auto backBundle = entry(back.entries, "payload/Synth.vst3");
    CHECK(backBundle && backBundle->bundleFiles.size() == bundleFileCount);
    auto built = product;
    Diagnostics dapply;
    CHECK(applyMacStage(built, base.u8string(), back, dapply));
    dump(dapply);
    auto& m = built.packages[0];
    auto toolItem = item(m, "./usr/local/bin/tool");
    auto copyItem = item(m, "./usr/local/bin/tool-copy");
    CHECK(toolItem && hasSignature(toolItem->source, Kind::MachO));
    CHECK(copyItem && hasSignature(copyItem->source, Kind::MachO));
    auto exe = item(m, "." + vst3 + "/Contents/MacOS/Synth");
    CHECK(exe && hasSignature(exe->source, Kind::MachO));
    if (links) {
        auto presets = item(m, "." + vst3 + "/Contents/Resources/Presets");
        CHECK(presets && presets->link == "Banks" && presets->mode == pkg::kLinkMode && presets->size == 5);
        CHECK(!item(m, "." + vst3 + "/Contents/Resources/Presets/c.txt"));
        auto toolLink = item(m, "./usr/local/bin/tool-link");
        CHECK(toolLink && toolLink->link == "tool" && toolLink->mode == pkg::kLinkMode);
        // A copy of the staging folder with the folder instead of the link to it.
        fs::remove(stagedLink);
        write(stagedLink / "c.txt", "c");
        auto lost = product;
        Diagnostics dlost;
        CHECK(!applyMacStage(lost, base.u8string(), back, dlost));
        CHECK(hasMessage(dlost, "KOMPOU0418", "Contents/Resources/Presets"));
        fs::remove_all(stagedLink);
        fs::create_directory_symlink("Banks", stagedLink);
    }
    auto resources = item(m, "." + vst3 + "/Contents/_CodeSignature/CodeResources");
    CHECK(resources && read(resources->source) == "<plist>signed</plist>");
    auto signatureDir = item(m, "." + vst3 + "/Contents/_CodeSignature");
    CHECK(signatureDir && signatureDir->directory);
    CHECK(!item(m, "." + vst3 + "/Contents/Resources/b.txt"));  // stays in Extras
    auto readmeItem = item(m, "./Library/Application Support/Synth/readme.txt");
    CHECK(readmeItem && readmeItem->source == product.packages[0].payload.back().source);
    auto& x = built.packages[1];
    CHECK_EQ(x.payload.size(), size_t(1));  // only its own file, from the signed folder
    CHECK(!x.payload.empty() && x.payload[0].source != product.packages[1].payload[0].source && read(x.payload[0].source) == "b");
    CHECK(built.packages[2].payload[1].source == product.packages[2].payload[1].source);  // the vendor's, skipped
    for (size_t i = 1; i < m.payload.size(); ++i) CHECK(!pkg::payloadPathLess(m.payload[i].path, m.payload[i - 1].path));
    CHECK(m.installKBytes > 0);

    // A tool rebuilt after staging, a stage made for a .msi, a .pkg stage given to an .msi build: KOMPOU0418.
    auto before = read((base / "payload/bin/tool").u8string());
    write(base / "payload/bin/tool", makeMachO(AS::None, 'y'));
    auto changed = product;
    Diagnostics dch;
    CHECK(!applyMacStage(changed, base.u8string(), back, dch));
    CHECK(hasMessage(dch, "KOMPOU0418", "changed since it was staged"));
    write(base / "payload/bin/tool", before);
    Stage msi = back;
    msi.target = "msi";
    auto p2 = product;
    Diagnostics dm;
    CHECK(!applyMacStage(p2, base.u8string(), msi, dm));
    CHECK(hasCode(dm, "KOMPOU0418"));
    std::string caHost;
    Diagnostics dw;
    CHECK(!applyStage(pkg, back, caHost, dw));
    CHECK(hasMessage(dw, "KOMPOU0418", "was made for a .pkg"));

    // The .pkg: unsigned without the installer certificate, signed with it, then notarized.
    auto pkgFile = write(g_work / "mac-out" / "plugin.pkg", makeXar("<xar><toc/></xar>"));
    Config noInstaller;
    noInstaller.signer = SignerType::Rcodesign;
    Diagnostics dn;
    CHECK(signMacPackage(pkgFile, fake, noInstaller, secrets, dn, [](const std::string&) {}));
    CHECK(hasMessage(dn, "KOMPOU0423", "is not signed"));
    CHECK(!pkgHasSignature(pkgFile));
    CHECK(macPackageStep(&noInstaller, pkgFile).find("not signed") != std::string::npos);

    Config withInstaller = noInstaller;
    withInstaller.developerIdInstaller.present = true;
    Diagnostics di;
    CHECK(signMacPackage(pkgFile, fake, withInstaller, secrets, di, [](const std::string&) {}));
    CHECK(pkgHasSignature(pkgFile));
    CHECK(hasMessage(di, "KOMPOU0423", "signed but not notarized"));

    NoOpSigner noop;
    write(fs::u8path(pkgFile), makeXar("<xar><toc/></xar>"));
    Diagnostics dnoop;
    CHECK(!signMacPackage(pkgFile, noop, withInstaller, secrets, dnoop, [](const std::string&) {}));
    CHECK(hasCode(dnoop, "KOMPOU0412"));

    Config quill = withInstaller;
    quill.signer = SignerType::Quill;
    Diagnostics dq;
    CHECK(!signMacPackage(pkgFile, fake, quill, secrets, dq, [](const std::string&) {}));
    CHECK(hasCode(dq, "KOMPOU0421"));

    // Notarization is the signer's (this one cannot: KOMPOU0421 from Signer::notarize).
    Config notarized = withInstaller;
    notarized.notarization.present = true;
    Diagnostics dnot;
    std::vector<std::string> notarizeLog;
    CHECK(!signMacPackage(pkgFile, fake, notarized, secrets, dnot, [&](const std::string& l) { notarizeLog.push_back(l); }));
    CHECK(hasMessage(dnot, "KOMPOU0421", "does not notarize"));
    CHECK(anyContains(notarizeLog, "notarizing plugin.pkg"));
    CHECK(macPackageStep(&notarized, pkgFile).find("then its notarization") != std::string::npos);
    CHECK(macPackageStep(nullptr, pkgFile).find("(pkg)") != std::string::npos);

    // A .pkg in a .dmg is signed and not notarized on its own.
    write(fs::u8path(pkgFile), makeXar("<xar><toc/></xar>"));
    Diagnostics dinner;
    std::vector<std::string> innerLog;
    CHECK(signMacPackage(pkgFile, fake, notarized, secrets, dinner, [&](const std::string& l) { innerLog.push_back(l); }, false));
    CHECK(pkgHasSignature(pkgFile));
    CHECK(dinner.items.empty());
    CHECK(!anyContains(innerLog, "notarizing"));

    // The .dmg: unsigned without the application certificate, signed with it, then notarized.
    auto dmgFile = write(g_work / "mac-out" / "plugin.dmg", makeDmg(AS::None));
    Diagnostics dmgNone;
    CHECK(signDiskImage(dmgFile, fake, noInstaller, secrets, dmgNone, [](const std::string&) {}));
    CHECK(hasMessage(dmgNone, "KOMPOU0423", "plugin.dmg is not signed"));
    CHECK(dmgSignature(dmgFile) == AS::None);
    Config withApplication = withInstaller;
    withApplication.developerIdApplication.present = true;
    Diagnostics dmgSigned;
    CHECK(signDiskImage(dmgFile, fake, withApplication, secrets, dmgSigned, [](const std::string&) {}));
    CHECK(dmgSignature(dmgFile) == AS::Certificate);
    CHECK(hasMessage(dmgSigned, "KOMPOU0423", "signed but not notarized"));
    write(fs::u8path(dmgFile), makeDmg(AS::None));
    Diagnostics dmgNoop;
    CHECK(!signDiskImage(dmgFile, noop, withApplication, secrets, dmgNoop, [](const std::string&) {}));
    CHECK(hasCode(dmgNoop, "KOMPOU0412"));
    Config dmgQuill = withApplication;
    dmgQuill.signer = SignerType::Quill;
    Diagnostics dmgQ;
    CHECK(!signDiskImage(dmgFile, fake, dmgQuill, secrets, dmgQ, [](const std::string&) {}));
    CHECK(hasCode(dmgQ, "KOMPOU0421"));
    Config dmgNotarized = withApplication;
    dmgNotarized.notarization.present = true;
    Diagnostics dmgNot;
    std::vector<std::string> dmgLog;
    CHECK(!signDiskImage(dmgFile, fake, dmgNotarized, secrets, dmgNot, [&](const std::string& l) { dmgLog.push_back(l); }));
    CHECK(hasMessage(dmgNot, "KOMPOU0421", "does not notarize"));
    CHECK(anyContains(dmgLog, "notarizing plugin.dmg"));

    // What --dry-run says of a .dmg build.
    auto step = macPackageStep(&dmgNotarized, "Synth.pkg", "out/plugin.dmg");
    CHECK(step.find("Synth.pkg (pkg)") != std::string::npos && step.find("out/plugin.dmg (dmg), then its notarization") != std::string::npos);
    CHECK(step.find("(pkg), then its notarization") == std::string::npos);
    CHECK(macPackageStep(&noInstaller, "Synth.pkg", "out/plugin.dmg").find("not signed (no developerIdApplication)") != std::string::npos);
}
#endif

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
        {"cabinet_names", test_cabinet_names},
        {"apple_detection", test_apple_detection},
        {"apple_config", test_apple_config},
        {"gpg_config", test_gpg_config},
        {"gpg_arguments", test_gpg_arguments},
#if KOMPOU_LINUX_TARGETS
        {"rpm_signature_tag", test_rpm_signature_tag},
        {"rpm_signing", test_rpm_signing},
#endif
        {"rcodesign_arguments", test_rcodesign_arguments},
        {"quill_and_apple_arguments", test_quill_and_apple_arguments},
#if KOMPOU_MACOS_TARGETS
        {"mac_stage", test_mac_stage},
        {"lost_entitlements", test_lost_entitlements},
#endif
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
