// `kompou stage` and `kompou sign`: the steps of code signing one by one, so that a CI job that holds
// the signing credentials runs nothing but the signing (docs/signing.md):
//
//   kompou stage installer.ts -o staging                         copy the files to sign (no secrets)
//   kompou sign --stage payload staging --signing signing.json   sign them (reads only the staging folder)
//   kompou build installer.ts --payload staging                  build from the signed files (no secrets)
//   kompou sign --stage msi out.msi --payload staging --signing signing.json
//
// and for a macOS package (docs/signing.md#macos-packages):
//
//   kompou stage installer.ts --target pkg -o staging
//   kompou sign --stage payload staging --signing signing.json
//   kompou build installer.ts --target pkg --payload staging
//   kompou sign --stage pkg out.pkg --signing signing.json      sign the .pkg, notarize it
//
// `kompou build --signing signing.json` runs the same steps in one process.
#include "cli/Commands.h"

#include "core/Diagnostics.h"
#include "core/Paths.h"
#include "pipeline/BuildPipeline.h"
#include "sign/Config.h"
#include "sign/Detect.h"
#include "sign/Package.h"
#include "sign/Signer.h"
#include "sign/Stage.h"
#if KOMPOU_MACOS_TARGETS
#include "sign/MacStage.h"
#endif

#include <cstdio>
#include <filesystem>

namespace fs = std::filesystem;

namespace kompou::cli {

namespace {

void logLine(const std::string& line) { fprintf(stderr, "%s\n", line.c_str()); }

void warnNoTimestamp(const sign::Config& c, Diagnostics& d) {
    if (c.timestamp.none)
        d.warning("KOMPOU0405", "signing.json.timestamp", "the signatures get no timestamp",
                  "Without a timestamp a signature stops being valid when the certificate expires. Use \"timestamp\": \"none\"\n"
                  "for test builds only, and give timestamp servers for releases.");
}

} // namespace

int cmdStage(const ParsedArgs& a) {
    bool json = a.has("--json-diagnostics");
    if (a.get("--out").empty()) {
        fprintf(stderr, "usage: kompou stage [installer.ts] -o <staging folder> [--target msi|pkg]\n");
        return 2;
    }
    std::error_code ec;
    pipeline::BuildRequest req;
    if (a.has("--target")) {
        auto target = pipeline::parseTarget(a.get("--target"));
        if (!target || *target == pipeline::Target::Dmg) {
            Diagnostics d;
            d.error("KOMPOU0003", "--target", "kompou stage takes --target msi or pkg, not '" + a.get("--target") + "'",
                    "Stage the payload of a Windows Installer package (msi, the default) or of a macOS installer package (pkg).");
            return finishDiagnostics(d, json);
        }
        req.target = *target;
    }
    req.entry = fs::absolute(fs::u8path(a.positional.empty() ? "installer.ts" : a.positional[0]), ec).u8string();
    req.stagingDir = fs::absolute(fs::u8path(a.get("--out")), ec).u8string();
    req.stageOnly = true;
    req.culture = a.get("--culture");
    req.stringsDir = a.get("--strings");
    req.esbuildPath = a.get("--esbuild");
    req.caHostDll = a.get("--cahost");
    Diagnostics d;
    try {
        pipeline::runBuild(req, d, logLine);
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    return finishDiagnostics(d, json);
}

int cmdSign(const ParsedArgs& a) {
    bool json = a.has("--json-diagnostics");
    std::string stage = a.get("--stage");
    bool dryRun = a.has("--dry-run");
    if ((stage != "payload" && stage != "msi" && stage != "pkg") || a.positional.empty() || (a.get("--signing").empty() && !dryRun)) {
        fprintf(stderr,
                "usage: kompou sign --stage payload <staging folder> --signing <signing.json> [--dry-run]\n"
                "       kompou sign --stage msi <package.msi> --signing <signing.json> [--payload <staging folder>] [--dry-run]\n"
                "       kompou sign --stage pkg <package.pkg> --signing <signing.json> [--dry-run]\n");
        return 2;
    }
    Diagnostics d;
    if (stage == "pkg" && !pipeline::kMacosTargets) {
        pipeline::refuseMacosTargets("--stage pkg", d);
        return finishDiagnostics(d, json);
    }
    try {
        sign::Config config;
        sign::Secrets secrets;
        if (!a.get("--signing").empty()) {
            if (!sign::loadConfig(a.get("--signing"), config, d)) return finishDiagnostics(d, json);
            warnNoTimestamp(config, d);
        }
        sign::SignerOptions so;
        so.log = logLine;
        PrivateFolder work("sign");
        so.workDir = work.path.u8string();

        if (stage == "payload") {
            sign::Stage st;
            if (!sign::readStage(a.positional[0], st, d)) return finishDiagnostics(d, json);
            sign::logPlan(st, logLine);
            if (dryRun) return finishDiagnostics(d, json);
            if (st.payloadSigned) {
                logLine("the payload in " + st.dir + " is already signed; nothing to do (stage it again to sign new files)");
                return finishDiagnostics(d, json);
            }
            auto signer = sign::makeSigner(config, secrets, so, d);
            if (!signer) return finishDiagnostics(d, json);
            if (sign::signPayload(st, *signer, config, secrets, d, logLine))
                logLine("signed the payload in " + st.dir + "; next: kompou build <installer.ts>" +
                        (st.target == "pkg" ? " --target pkg" : "") + " --payload \"" + st.dir + "\"");
            return finishDiagnostics(d, json);
        }

#if KOMPOU_MACOS_TARGETS
        if (stage == "pkg") {
            std::error_code ec;
            std::string pkgPath = fs::absolute(fs::u8path(a.positional[0]), ec).u8string();
            if (dryRun) {
                logLine("  " + sign::macPackageStep(a.get("--signing").empty() ? nullptr : &config, pkgPath));
                return finishDiagnostics(d, json);
            }
            if (!fs::is_regular_file(fs::u8path(pkgPath), ec)) {
                d.error("KOMPOU0400", pkgPath, pkgPath + " was not found", "Give the .pkg that kompou build --target pkg wrote.");
                return finishDiagnostics(d, json);
            }
            if (sign::pkgHasSignature(pkgPath)) {
                d.error("KOMPOU0421", pkgPath, pkgPath + " is signed already",
                        "A .pkg has one signature. Build it again (kompou build --target pkg --payload <staging folder>) and sign that.");
                return finishDiagnostics(d, json);
            }
            if (!sign::isAppleSigner(config.signer) && config.signer != sign::SignerType::Command) {
                d.error("KOMPOU0421", "signing.json.signer", std::string(sign::signerName(config.signer)) + " cannot sign a macOS package",
                        "Use \"signer\": \"rcodesign\" (every platform) or \"apple\" (on a Mac).");
                return finishDiagnostics(d, json);
            }
            auto signer = sign::makeSigner(config, secrets, so, d);
            if (!signer) return finishDiagnostics(d, json);
            if (sign::signMacPackage(pkgPath, *signer, config, secrets, d, logLine) && !d.hasErrors()) logLine("signed " + pkgPath);
            return finishDiagnostics(d, json);
        }
#endif

        // --stage msi
        std::error_code ec;
        std::string msiPath = fs::absolute(fs::u8path(a.positional[0]), ec).u8string();
        sign::Stage st;
        bool haveStage = !a.get("--payload").empty();
        if (haveStage && !sign::readStage(a.get("--payload"), st, d)) return finishDiagnostics(d, json);
        ir::Signing policy = haveStage ? st.policy : ir::Signing{};
        if (dryRun) {
            for (auto& cab : sign::packageCabinets(msiPath)) logLine("  sign  cab   " + fs::u8path(cab).filename().u8string());
            logLine("  sign  msi   " + fs::u8path(msiPath).filename().u8string());
            return finishDiagnostics(d, json);
        }
        auto signer = sign::makeSigner(config, secrets, so, d);
        if (!signer) return finishDiagnostics(d, json);
        if (sign::signPackage(msiPath, haveStage ? &st : nullptr, policy, *signer, config, secrets, false, d, logLine))
            logLine("signed " + msiPath);
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    return finishDiagnostics(d, json);
}

} // namespace kompou::cli
