#include "pipeline/BuildPipeline.h"

#include "core/Json.h"
#include "core/PackageTime.h"
#include "core/Paths.h"
#include "core/Process.h"
#include "core/Text.h"
#include "frontend/Frontend.h"
#include "ir/FromJson.h"
#include "ir/Localization.h"
#include "lint/Lint.h"
#include "msi/Build.h"
#include "msi/Compare.h"
#include "msi/Dump.h"
#include "msi/Lower.h"
#include "msi/Preview.h"
#include "msi/Validate.h"
#include "sign/Config.h"
#include "sign/Package.h"
#include "sign/Signer.h"
#include "sign/Stage.h"
#if KOMPOU_MACOS_TARGETS
#include "dmg/Build.h"
#include "pkg/Build.h"
#include "pkg/Check.h"
#include "pkg/Languages.h"
#include "pkg/Lower.h"
#include "pkg/Uninstaller.h"
#include "sign/MacStage.h"
#endif
#if KOMPOU_LINUX_TARGETS
#include "linuxpkg/Check.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/Lower.h"
#include "linuxpkg/Rpm.h"
#include "sign/RpmPackage.h"
#endif

#include <choc/text/choc_JSON.h>

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <fstream>

namespace fs = std::filesystem;

namespace kompou::pipeline {

namespace {

/// The CA host DLLs are embedded in kompou.exe and kompou-gui.exe as RCDATA resources
/// (see src/CMakeLists.txt).
std::string extractEmbeddedCaHost(ir::Platform platform, const fs::path& dir) {
    const char* arch = platform == ir::Platform::X86 ? "x86" : platform == ir::Platform::Arm64 ? "arm64" : "x64";
    const wchar_t* name = platform == ir::Platform::X86     ? L"KOMPOU_CAHOST_X86"
                          : platform == ir::Platform::Arm64 ? L"KOMPOU_CAHOST_ARM64"
                                                            : L"KOMPOU_CAHOST_X64";
    HRSRC res = FindResourceW(nullptr, name, MAKEINTRESOURCEW(10) /*RT_RCDATA*/);
    if (!res) return {};
    HGLOBAL h = LoadResource(nullptr, res);
    DWORD size = SizeofResource(nullptr, res);
    const void* data = LockResource(h);
    if (!data || !size) return {};
    auto path = dir / (std::string("kompou-cahost-") + arch + ".dll");
    std::ofstream f(path, std::ios::binary);
    f.write(static_cast<const char*>(data), size);
    return path.u8string();
}

/// The protocol version of a CA host DLL (its KOMPOU_CAHOST_PROTOCOL resource; 0 = older than
/// protocol 2, which introduced the resource). Reads resources only: works for every architecture.
int caHostProtocol(const fs::path& dll) {
    HMODULE m = LoadLibraryExW(dll.wstring().c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) return 0;
    int version = 0;
    if (HRSRC res = FindResourceW(m, L"KOMPOU_CAHOST_PROTOCOL", MAKEINTRESOURCEW(10) /*RT_RCDATA*/)) {
        HGLOBAL h = LoadResource(m, res);
        const char* data = h ? static_cast<const char*>(LockResource(h)) : nullptr;
        if (data) version = std::atoi(std::string(data, SizeofResource(m, res)).c_str());
    }
    FreeLibrary(m);
    return version;
}

/// Embeds the code of the package's deferred, rollback and commit script actions in `dll` (a
/// private copy of the CA host) as the RCDATA resource KOMPOU_DEFERRED_SCRIPTS: a JSON object
/// action id -> bundled code. Those actions may run as LocalSystem, so the host takes their code
/// from this resource (part of the package) and never from CustomActionData (cahost/CaHost.cpp).
bool embedDeferredScripts(const ir::Package& pkg, const fs::path& dll, Diagnostics& d) {
    auto scripts = choc::value::createObject("DeferredScripts");
    bool any = false;
    for (auto& ca : pkg.customActions)
        if (ca.execute != "immediate") {
            scripts.addMember(ca.id, ca.bundledCode);
            any = true;
        }
    if (!any) return true;
    if (caHostProtocol(dll) < 4) {
        d.error("KOMPOU0212", "customActions",
                "the CA host DLL is too old for the deferred script actions of this kompou version",
                "Use the host DLL of this kompou version: omit --cahost to use the embedded one, or rebuild\n"
                "kompou-cahost-<arch>.dll from the same source tree (docs/build.md).");
        return false;
    }
    auto json = choc::json::toString(scripts);
    auto fail = [&](const std::string& step, DWORD error) {
        d.error("KOMPOU0211", "customActions",
                "could not embed the deferred custom action scripts in the CA host DLL (" + step + ", error " +
                    std::to_string(error) + ")",
                "Check that the host DLL (--cahost) is a valid, writable PE file and that no other process locks the work folder.");
        return false;
    };
    HANDLE h = BeginUpdateResourceW(dll.wstring().c_str(), FALSE);
    if (!h) return fail("BeginUpdateResource", GetLastError());
    if (!UpdateResourceW(h, MAKEINTRESOURCEW(10) /*RT_RCDATA*/, L"KOMPOU_DEFERRED_SCRIPTS",
                         MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL), json.data(), DWORD(json.size()))) {
        DWORD error = GetLastError();
        EndUpdateResourceW(h, TRUE);
        return fail("UpdateResource", error);
    }
    if (!EndUpdateResourceW(h, FALSE)) return fail("EndUpdateResource", GetLastError());
    return true;
}

/// Embeds the settings of the package's native actions (firewall rules, configuration edits,
/// scheduled tasks, programs to close) in `dll` as the RCDATA resource KOMPOU_NATIVE. The deferred
/// actions take every setting without a [reference] from there (cahost/Native.cpp).
bool embedNativeSettings(const ir::Package& pkg, const fs::path& dll, Diagnostics& d) {
    if (pkg.native.empty()) return true;
    if (caHostProtocol(dll) < 4) {
        d.error("KOMPOU0212", pkg.native.front().where,
                "the CA host DLL is too old for firewall rules, configuration edits, scheduled tasks and closeApplications",
                "Use the host DLL of this kompou version: omit --cahost to use the embedded one, or rebuild\n"
                "kompou-cahost-<arch>.dll from the same source tree (docs/build.md).");
        return false;
    }
    auto entries = choc::value::createObject("");
    for (auto& e : pkg.native) {
        if (entries.hasObjectMember(e.id)) continue;  // reported by the lowering step (KOMPOU1601)
        auto x = choc::value::createObject("");
        x.addMember("kind", e.kind);
        x.addMember("spec", choc::json::parse(e.spec));
        auto formatted = choc::value::createEmptyArray();
        for (auto& f : e.formatted) formatted.addArrayElement(f);
        x.addMember("formatted", formatted);
        entries.addMember(e.id, x);
    }
    auto root = choc::value::createObject("");
    root.addMember("entries", entries);
    auto json = choc::json::toString(root);
    auto fail = [&](const std::string& step, DWORD error) {
        d.error("KOMPOU0211", pkg.native.front().where,
                "could not embed the native action settings in the CA host DLL (" + step + ", error " + std::to_string(error) + ")",
                "Check that the host DLL (--cahost) is a valid, writable PE file and that no other process locks the work folder.");
        return false;
    };
    HANDLE h = BeginUpdateResourceW(dll.wstring().c_str(), FALSE);
    if (!h) return fail("BeginUpdateResource", GetLastError());
    if (!UpdateResourceW(h, MAKEINTRESOURCEW(10) /*RT_RCDATA*/, L"KOMPOU_NATIVE", MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                         json.data(), DWORD(json.size()))) {
        DWORD error = GetLastError();
        EndUpdateResourceW(h, TRUE);
        return fail("UpdateResource", error);
    }
    if (!EndUpdateResourceW(h, FALSE)) return fail("EndUpdateResource", GetLastError());
    return true;
}

bool writeText(const std::string& path, const std::string& text) {
    auto p = fs::u8path(path);
    std::error_code ec;
    if (p.has_parent_path()) fs::create_directories(p.parent_path(), ec);
    std::ofstream f(p, std::ios::binary);
    f << text;
    return bool(f);
}

/// The definition evaluated for one culture: the IR and the request with "{culture}" resolved.
struct Evaluated {
    fs::path entryPath;
    frontend::Options fo;
    BuildRequest req;
    ir::Package pkg;
    // A macOS package in several languages: the loc() texts of `pkg`, and the definition in the other cultures.
    std::vector<ir::LocUse> locUses;
    std::vector<ir::Translation> translations;
};

/// installer.ts -> definition JSON -> IR (+ culture, strings, custom action scripts, lint): the part of
/// the pipeline that every target shares.
bool evaluate(const BuildRequest& request, Diagnostics& d, const Log& log, BuildResult& result, Evaluated& ev) {
    std::error_code ec;
    ev.entryPath = fs::absolute(fs::u8path(request.entry), ec);
    auto& entryPath = ev.entryPath;

    auto& fo = ev.fo;
    fo.entry = entryPath.u8string();
    fo.esbuildPath = request.esbuildPath;
    fo.target = targetName(request.target);
    std::string defJson;
    if (!frontend::evaluateDefinition(fo, defJson, d)) return false;

    // The culture of this build and its strings file; loc("Id") texts are replaced in the
    // evaluated definition. A macOS package can have several (macos.pkg.cultures): the first one is that of the build, and
    // --culture builds a package in that one alone.
    ir::Culture culture;
    std::vector<ir::Culture> cultures;
    if (isMacos(request.target) && request.culture.empty() && !ir::packageCultures(defJson, cultures, d)) return false;
    if (!cultures.empty()) culture = cultures[0];
    else if (!ir::resolveCulture(request.culture, defJson, culture, d)) return false;
    const std::string untranslated = cultures.size() > 1 ? defJson : std::string();
    result.culture = culture.name;
    std::string stringsDir = request.stringsDir.empty()
                                 ? (entryPath.parent_path() / "strings").u8string()
                                 : fs::absolute(fs::u8path(request.stringsDir), ec).u8string();
    ir::StringFile strings;
    if (!ir::loadStringFile(stringsDir, culture, strings, d)) return false;
    auto& locUses = ev.locUses;
    if (!ir::substituteLoc(defJson, culture, strings, stringsDir, locUses, d)) return false;
    if (culture.requested || !strings.path.empty())
        log("culture " + culture.name + (strings.path.empty() ? std::string() : " (" + strings.path + ")"));

    ev.req = request;
    auto& req = ev.req;
    for (auto* p : {&req.outputPath, &req.dumpTablesPath, &req.dumpIrPath, &req.baselinePath})
        *p = replaceAll(*p, "{culture}", culture.name);

    if (!req.dumpIrPath.empty()) {
        std::string text = defJson;
        try {
            text = json::toString(json::parse(defJson), true) + "\n";
        } catch (...) {
        }
        if (!writeText(req.dumpIrPath, text)) {
            d.error("KOMPOU4007", "--dump-ir", "could not write " + req.dumpIrPath, "Check the --dump-ir path.");
            return false;
        }
        log("wrote " + req.dumpIrPath);
    }

    auto& pkg = ev.pkg;
    if (!ir::packageFromJson(defJson, entryPath.parent_path().u8string(), pkg, d)) return false;
    ir::applyCulture(pkg, culture, strings, locUses, d, request.target == Target::Msi);
    for (size_t i = 1; i < cultures.size(); ++i) {
        ir::Translation t;
        t.culture = cultures[i];
        std::string json = untranslated;
        ir::StringFile texts;
        if (!ir::loadStringFile(stringsDir, t.culture, texts, d) || !ir::substituteLoc(json, t.culture, texts, stringsDir, t.uses, d))
            return false;
        Diagnostics again;  // the warnings are those of the first culture
        if (!ir::packageFromJson(json, entryPath.parent_path().u8string(), t.pkg, again)) {
            for (auto& x : again.items)
                if (x.severity == Severity::Error) d.add(x);
            return false;
        }
        t.pkg.product.culture = t.culture.name;
        log("culture " + t.culture.name + (texts.path.empty() ? std::string() : " (" + texts.path + ")"));
        ev.translations.push_back(std::move(t));
    }
    // Script custom actions run in Windows Installer only; for the other targets they are reported
    // (pkg::check, linuxpkg::check) and not compiled.
    if (request.target == Target::Msi && !frontend::bundleCustomActions(pkg, fo, d)) return false;
    lint::run(pkg, d);
    return true;
}

/// The default output: <entry name>.<extension of the target> next to the entry.
std::string defaultOutput(const fs::path& entryPath, Target target) {
    return (entryPath.parent_path() / (entryPath.stem().u8string() + "." + targetName(target))).u8string();
}

#if KOMPOU_MACOS_TARGETS || KOMPOU_LINUX_TARGETS
/// The time to write into the package, or nullopt with KOMPOU4104.
std::optional<int64_t> timeOfPackage(Diagnostics& d) {
    auto time = packageTime();
    if (!time)
        d.error("KOMPOU4104", "SOURCE_DATE_EPOCH", "SOURCE_DATE_EPOCH is not a number of seconds since 1970",
                "Set it to the time of the release as seconds since 1970 (e.g. git log -1 --format=%ct), or unset it.");
    return time;
}
#endif

#if KOMPOU_LINUX_TARGETS
/// The package of Debian and Ubuntu (.deb), or of Fedora, RHEL and openSUSE (.rpm).
void buildLinux(Evaluated& ev, BuildResult& result, Diagnostics& d, const Log& log) {
    std::error_code ec;
    auto& req = ev.req;
    const std::string target = targetName(req.target);
    const std::string out = fs::absolute(fs::u8path(req.outputPath.empty() ? defaultOutput(ev.entryPath, req.target) : req.outputPath), ec).u8string();
    linuxpkg::Layout layout;
    if (!linuxpkg::check(ev.pkg, target, layout, d) || d.hasErrors()) return;
    log("checked the definition for " + aPackage(target) + " (" + std::to_string(layout.components) + " components, " + std::to_string(layout.files) + " files)");
    auto time = timeOfPackage(d);
    if (!time) return;
    auto product = linuxpkg::lower(ev.pkg, layout, target, d);
    if (d.hasErrors()) return;
    const bool rpm = req.target == Target::Rpm;
    // Signing (docs/linux.md#signing): an .rpm as a whole, after it is built. The command line refuses it for a .deb.
    sign::Config config;
    sign::Secrets secrets;
    std::unique_ptr<sign::Signer> signer;
    if (!req.signingConfig.empty()) {
        if (!sign::loadConfig(req.signingConfig, config, d)) return;
        if (auto why = sign::unsupportedKind(config, sign::Kind::Rpm); !why.empty()) {
            d.error("KOMPOU0421", "signing.json.signer", why, "Use \"signer\": \"gpg\" in the signing.json of the .rpm build; see docs/linux.md#signing.");
            return;
        }
    }
    if (req.dryRun) {
        log("signing plan for " + product.name + " " + linuxpkg::fullVersion(product) + ":\n  sign  rpm     " + out + "\n  the signature of an .rpm covers its files, which are not signed on their own");
        return;
    }
    if (!req.signingConfig.empty()) {
        // Before the build, so that a missing key or tool is reported first.
        sign::SignerOptions so;
        so.log = log;
        signer = sign::makeSigner(config, secrets, so, d);
        if (!signer) return;
    }
    // The writers report a folder that cannot be made.
    fs::create_directories(fs::u8path(out).parent_path(), ec);
    if (!(rpm ? linuxpkg::buildRpm : linuxpkg::buildDeb)(product, out, *time, d)) return;
    if (signer && !sign::signRpm(out, *signer, config, secrets, d, log)) {
        fs::remove(fs::u8path(out), ec);  // not a package without the signature that was asked for
        return;
    }
    result.built = true;
    result.outputPath = out;
    result.components = layout.components;
    result.files = layout.files;
    log("built " + out + " (" + product.name + " " + linuxpkg::fullVersion(product) + " for " + (rpm ? linuxpkg::rpmArchitecture : linuxpkg::debArchitecture)(product.platform) + ", " +
        std::to_string(layout.files) + " files" + (signer ? ", signed" : "") + ")");
}
#endif

#if KOMPOU_MACOS_TARGETS
/// The macOS installer package (.pkg) or disk image (.dmg).
void buildMacos(Evaluated& ev, BuildResult& result, Diagnostics& d, const Log& log) {
    std::error_code ec;
    auto& req = ev.req;
    std::string out = fs::absolute(fs::u8path(req.outputPath.empty() ? defaultOutput(ev.entryPath, req.target) : req.outputPath), ec)
                          .u8string();
    pkg::Layout layout;
    if (!pkg::check(ev.pkg, targetName(req.target), layout, d) || d.hasErrors()) return;
    log("checked the definition for a ." + std::string(targetName(req.target)) + " (" + std::to_string(layout.components) +
        " components, " + std::to_string(layout.files) + " files)");
    auto time = timeOfPackage(d);
    if (!time) return;
    auto product = pkg::lower(ev.pkg, layout, d);
    pkg::localize(product, ev.pkg, ev.locUses, ev.translations, d);
    if (d.hasErrors()) return;

    // Code signing (sign/MacStage.h): the bundles and Mach-O files, then the .pkg is built from the signed
    // copies, then it is signed and notarized. A .dmg: the .pkg and its uninstaller are built in the work folder and
    // signed, then the disk image with them is written, signed and notarized.
    PrivateFolder workFolder("pkg");
    const auto& work = workFolder.path;
    const bool diskImage = req.target == Target::Dmg;
    const std::string packageName = dmg::fileNameFor(ev.pkg.product.name) + ".pkg";
    const std::string pkgOut = diskImage ? (work / "image" / fs::u8path(packageName)).u8string() : out;
    // The uninstaller (pkg/Uninstaller.h), next to the package: in the output folder, or on the volume of the disk image.
    const std::string uninstallerName = "Uninstall " + fs::u8path(pkgOut).stem().u8string() + ".pkg";
    const std::string uninstallerOut = (fs::u8path(pkgOut).parent_path() / fs::u8path(uninstallerName)).u8string();
    sign::Config config;
    sign::Secrets secrets;
    std::unique_ptr<sign::Signer> signer;
    sign::Stage stage;
    bool staged = false;
    if (!req.signingConfig.empty() && !req.stageOnly) {
        if (!sign::loadConfig(req.signingConfig, config, d)) return;
        if (!sign::isAppleSigner(config.signer) && config.signer != sign::SignerType::Command) {
            d.error("KOMPOU0421", "signing.json.signer", std::string(sign::signerName(config.signer)) + " cannot sign a macOS package",
                    "Use \"signer\": \"rcodesign\" (every platform) or \"apple\" (on a Mac) in the signing.json of the .pkg build;\n"
                    "see docs/signing.md#macos-packages.");
            return;
        }
        if (config.timestamp.none)
            d.warning("KOMPOU0405", "signing.json.timestamp", "the signatures get no timestamp",
                      "Without a timestamp a signature stops being valid when the certificate expires, and Apple does not\n"
                      "notarize it. Use \"timestamp\": \"none\" for test builds only.");
    }
    auto makeSigner = [&] {
        fs::create_directories(work, ec);
        sign::SignerOptions so;
        so.log = log;
        so.workDir = work.u8string();
        signer = sign::makeSigner(config, secrets, so, d);
        return signer != nullptr;
    };
    if (!req.payloadDir.empty()) {
        if (!sign::readStage(req.payloadDir, stage, d) || !sign::applyMacStage(product, ev.pkg.baseDir, stage, d)) return;
        staged = true;
        log("using the signed payload in " + stage.dir);
        if (!req.signingConfig.empty() && !makeSigner()) return;
    } else if (!req.signingConfig.empty() || req.stageOnly || req.dryRun) {
        std::string dir = req.stagingDir.empty() ? (work / "staging").u8string() : req.stagingDir;
        if (!sign::prepareMacStage(ev.pkg, product, dir, req.dryRun, stage, d)) return;
        sign::logPlan(stage, log);
        if (req.dryRun) {
            const sign::Config* c = req.signingConfig.empty() ? nullptr : &config;
            bool uninstaller = ev.pkg.macos.pkg.uninstaller.enabled && !pkg::uninstaller(ev.pkg, product).packages.empty();
            if (diskImage) {
                log("  " + sign::macPackageStep(c, packageName, out, uninstaller ? uninstallerName : std::string()));
            } else {
                log("  " + sign::macPackageStep(c, out));
                if (uninstaller) log("  " + sign::macPackageStep(c, uninstallerOut));
            }
            return;
        }
        if (req.stageOnly) {
            log("staged the payload in " + stage.dir + "; next: kompou sign --stage payload \"" + stage.dir + "\" --signing <signing.json>");
            return;
        }
        if (!makeSigner()) return;
        bool code = std::any_of(stage.entries.begin(), stage.entries.end(), [](auto& e) { return e.action != sign::Action::Skip; });
        if (code && signer->adHoc())
            d.warning("KOMPOU0423", "signing.json.developerIdApplication", "the code of the package is signed ad hoc",
                      "An ad hoc signature has no certificate: Gatekeeper does not accept it in a downloaded package. Add\n"
                      "\"developerIdApplication\" to signing.json for a release.");
        if (!sign::signPayload(stage, *signer, config, secrets, d, log)) return;
        if (!sign::applyMacStage(product, ev.pkg.baseDir, stage, d)) return;
        staged = true;
    }

    // The folder of the package, as for a .msi and a .dmg. pkg::build reports one that cannot be made.
    fs::create_directories(fs::u8path(pkgOut).parent_path(), ec);
    if (!pkg::build(product, pkgOut, *time, d)) return;
    std::string built = "(" + std::to_string(product.packages.size()) + " packages, " + std::to_string(layout.files) + " files)";
    // Signs a package. One inside a disk image is not notarized on its own: the notarization of the .dmg covers it.
    auto finish = [&](const std::string& path) {
        if (signer) return sign::signMacPackage(path, *signer, config, secrets, d, log, !diskImage) && !d.hasErrors();
        if (staged && !diskImage) log("next: kompou sign --stage pkg \"" + path + "\" --signing <signing.json>");
        return true;
    };
    // Writes and signs the uninstaller. False after an error; `written` stays false when there is none.
    auto buildUninstaller = [&](bool& written) {
        if (!ev.pkg.macos.pkg.uninstaller.enabled) return true;
        auto uninstaller = pkg::uninstaller(ev.pkg, product);
        if (uninstaller.packages.empty()) return true;  // nothing to uninstall
        if (!pkg::build(uninstaller, uninstallerOut, *time, d)) return false;
        written = true;
        log("built " + (diskImage ? uninstallerName : uninstallerOut) + " (the uninstaller)");
        return finish(uninstallerOut);
    };
    bool hasUninstaller = false;
    if (!diskImage) {
        result.built = true;
        result.outputPath = out;
        result.components = layout.components;
        result.files = layout.files;
        log("built " + out + " " + built);
        if (finish(out)) buildUninstaller(hasUninstaller);
        return;
    }

    // The disk image: the .pkg and the uninstaller (signed), then the .dmg itself.
    log("built " + packageName + " " + built);
    if (!finish(pkgOut) || !buildUninstaller(hasUninstaller)) return;
    const auto& m = ev.pkg.macos.dmg;
    dmg::DiskImage image;
    image.volumeName = m.volumeName.empty() ? ev.pkg.product.name : m.volumeName;
    image.packagePath = pkgOut;
    image.packageName = packageName;
    if (hasUninstaller) {
        image.uninstallerPath = uninstallerOut;
        image.uninstallerName = uninstallerName;
    }
    image.background = m.background;
    image.windowWidth = m.windowWidth;
    image.windowHeight = m.windowHeight;
    image.iconSize = m.iconSize;
    image.time = *time;
    if (!dmg::build(image, out, (work / "volume").u8string(), d)) return;
    result.built = true;
    result.outputPath = out;
    result.components = layout.components;
    result.files = layout.files;
    log("built " + out + " (the volume \"" + image.volumeName + "\" with " + packageName +
        (hasUninstaller ? " and " + uninstallerName : std::string()) + ")");
    if (signer && !sign::signDiskImage(out, *signer, config, secrets, d, log)) return;
    if (!signer && staged) log("nothing in " + out + " but the code is signed: build with --signing <signing.json> to sign the packages and the disk image");
}
#endif

/// The Windows Installer package (.msi): lowering, cabinets, signing, upgrade and ICE checks.
void buildWindowsInstaller(Evaluated& ev, BuildResult& result, Diagnostics& d, const Log& log) {
    std::error_code ec;
    auto& entryPath = ev.entryPath;
    auto& req = ev.req;
    auto& pkg = ev.pkg;

    // A private work folder per build (the GUI can build several times in one process).
    PrivateFolder workFolder("cahost");
    const auto& work = workFolder.path;

    msi::BuildOptions bo;
    std::string defaultOut = defaultOutput(entryPath, Target::Msi);
    bo.outputPath = fs::absolute(fs::u8path(req.outputPath.empty() ? defaultOut : req.outputPath), ec).u8string();
    bo.dumpTablesPath = req.dumpTablesPath;

    // The private copy of the CA host: the deferred scripts and native settings are embedded in it, then it is
    // signed with the payload, and then it is stored in the Binary table.
    std::string caHost;
    if (!pkg.customActions.empty() || !pkg.native.empty()) {
        caHost = req.caHostDll;
        if (caHost.empty()) caHost = extractEmbeddedCaHost(pkg.product.platform, work);
        // A missing DLL is reported by the lowering step (KOMPOU1300).
        if (!caHost.empty() && fs::is_regular_file(fs::u8path(caHost), ec)) {
            auto copy = work / "cahost.dll";
            fs::copy_file(fs::u8path(caHost), copy, fs::copy_options::overwrite_existing, ec);
            if (ec) {
                d.error("KOMPOU0211", "customActions", "could not copy the CA host DLL: " + ec.message(),
                        "Check the --cahost path and the temp folder.");
                return;
            }
            fs::permissions(copy, fs::perms::owner_write, fs::perm_options::add, ec);  // a read-only --cahost
            caHost = copy.u8string();
            if (!embedDeferredScripts(pkg, copy, d)) return;
            if (!embedNativeSettings(pkg, copy, d)) return;
        }
    }

    // Code signing (src/sign): payload -> cabinets and package -> the package itself, in this order. Signing
    // a file inside a finished package would break the package.
    sign::Config config;
    sign::Secrets secrets;
    std::unique_ptr<sign::Signer> signer;
    sign::Stage stage;
    bool staged = false, cabinetsSigned = false;
    if (!req.signingConfig.empty() && !req.stageOnly) {
        if (!sign::loadConfig(req.signingConfig, config, d)) return;
        if (sign::isAppleSigner(config.signer) || config.signer == sign::SignerType::Gpg) {
            d.error("KOMPOU0421", "signing.json.signer", std::string(sign::signerName(config.signer)) + " cannot sign a Windows Installer package",
                    "Use \"signer\": \"jsign\", \"signtool\" or \"command\" in the signing.json of the .msi build\n"
                    "(rcodesign, quill and apple sign macOS packages: --target pkg; gpg signs an .rpm: --target rpm).");
            return;
        }
        if (config.timestamp.none)
            d.warning("KOMPOU0405", "signing.json.timestamp", "the signatures get no timestamp",
                      "Without a timestamp a signature stops being valid when the certificate expires. Use \"timestamp\": \"none\"\n"
                      "for test builds only, and give timestamp servers for releases.");
    }
    auto makeSigner = [&] {
        sign::SignerOptions so;
        so.log = log;
        so.workDir = work.u8string();
        signer = sign::makeSigner(config, secrets, so, d);
        return signer != nullptr;
    };
    if (!req.payloadDir.empty()) {
        if (!sign::readStage(req.payloadDir, stage, d) || !sign::applyStage(pkg, stage, caHost, d)) return;
        staged = true;
        log("using the signed payload in " + stage.dir);
        if (!req.signingConfig.empty() && !makeSigner()) return;
    } else if (!req.signingConfig.empty() || req.stageOnly || req.dryRun) {
        // Errors of the definition first: nothing is signed (or staged for signing) for a package that cannot be built.
        if (d.hasErrors()) return;
        {
            Diagnostics check;
            msi::LowerOptions lo;
            lo.workDir = (work / "check").u8string();
            lo.caHostDll = caHost;
            fs::create_directories(fs::u8path(lo.workDir), ec);
            msi::LowerResult lr;
            bool lowered = msi::lower(pkg, lo, lr, check);
            if (!lowered || check.hasErrors()) {
                for (auto& x : check.items)
                    if (x.severity == Severity::Error) d.add(x);
                return;
            }
        }
        std::string dir = req.stagingDir.empty() ? (work / "staging").u8string() : req.stagingDir;
        if (!sign::prepareStage(pkg, caHost, dir, req.dryRun, stage, d)) return;
        sign::logPlan(stage, log);
        if (req.dryRun) {
            log(std::string("  then: ") + (pkg.media.layout == "external" ? "the external cabinets, then " : "") + "the package " +
                bo.outputPath + " (msi)");
            return;
        }
        if (req.stageOnly) {
            log("staged the payload in " + stage.dir + "; next: kompou sign --stage payload \"" + stage.dir + "\" --signing <signing.json>");
            return;
        }
        if (!makeSigner()) return;
        if (!sign::signPayload(stage, *signer, config, secrets, d, log)) return;
        if (!sign::applyStage(pkg, stage, caHost, d)) return;
        staged = true;
    }
    if (signer)
        bo.beforeWrite = [&](const std::vector<std::string>& cabinets, msi::Database& db) {
            cabinetsSigned = true;
            return sign::signCabinetsBeforeWrite(cabinets, db, *signer, stage.policy, work.u8string(), d, log);
        };

    bo.caHostDll = caHost;
    std::vector<std::string> extra;
    bo.extraOutputs = &extra;
    if (!msi::buildMsi(pkg, bo, d)) return;

    result.built = true;
    result.outputPath = bo.outputPath;
    result.components = pkg.components.size();
    for (auto& c : pkg.components) result.files += c.files.size();
    log("built " + bo.outputPath + " (" + std::to_string(result.components) + " components, " +
        std::to_string(result.files) + " files)");
    if (!extra.empty()) {
        // External cabinets or an uncompressed layout: the package needs these files.
        bool cabs = pkg.media.layout == "external";
        log("wrote " + std::to_string(extra.size()) + (cabs ? " cabinet(s)" : " file(s) of the uncompressed layout") +
            " next to the package" + (cabs ? ": " + [&] {
                std::string names;
                for (auto& x : extra) names += (names.empty() ? "" : ", ") + fs::u8path(x).filename().u8string();
                return names;
            }() : std::string()));
    }
    if (!bo.dumpTablesPath.empty()) log("wrote " + bo.dumpTablesPath);

    if (!req.baselinePath.empty()) {
        try {
            auto previous = msi::readSnapshot(req.baselinePath);
            auto current = msi::readSnapshot(bo.outputPath);
            Diagnostics upgrade;
            msi::checkUpgrade(previous, current, upgrade);
            log("baseline check against " + req.baselinePath + ": " + std::to_string(upgrade.count(Severity::Error)) +
                " error(s), " + std::to_string(upgrade.count(Severity::Warning)) + " warning(s)");
            for (auto& x : upgrade.items) d.add(x);
        } catch (const FatalError& e) {
            d.add(e.diag);
        }
    }

    // Dialog layout: the first control, bitmaps over controls and texts that do not fit (with the
    // fonts of this machine, as `kompou preview` draws them).
    try {
        for (auto& issue : msi::checkDialogs(bo.outputPath))
            d.warning(issue.code, issue.dialog + "." + issue.control, issue.message, issue.fix);
    } catch (const FatalError& e) {
        d.add(e.diag);
    }

    if (req.validate) {
        auto cub = msi::locateDariceCub(req.cubPath, d);
        if (!cub.empty()) {
            try {
                auto msgs = msi::runIceValidation(bo.outputPath, cub);
                Diagnostics ice;
                msi::iceToDiagnostics(msgs, ice);
                log("ICE validation: " + std::to_string(ice.count(Severity::Error)) + " error(s), " +
                    std::to_string(ice.count(Severity::Warning)) + " warning(s)");
                for (auto& x : ice.items) d.add(x);
            } catch (const FatalError& e) {
                d.add(e.diag);
            }
        }
    }
    // Sign last: signing adds a digital signature stream to the package.
    if (signer && !d.hasErrors())
        sign::signPackage(bo.outputPath, staged ? &stage : nullptr, stage.policy, *signer, config, secrets, cabinetsSigned, d, log);
    else if (staged && !d.hasErrors())
        log("next: kompou sign --stage msi \"" + bo.outputPath + "\" --payload \"" + stage.dir + "\" --signing <signing.json>");
}

} // namespace

const char* targetName(Target t) {
    switch (t) {  // no default: the compiler names a target that is missing here
    case Target::Msi: return "msi";
    case Target::Pkg: return "pkg";
    case Target::Dmg: return "dmg";
    case Target::Deb: return "deb";
    case Target::Rpm: return "rpm";
    }
    return "";
}

std::optional<Target> parseTarget(const std::string& name) {
    for (auto t : {Target::Msi, Target::Pkg, Target::Dmg, Target::Deb, Target::Rpm})
        if (name == targetName(t)) return t;
    return std::nullopt;
}

void refuseTarget(const std::string& what, Target t, Diagnostics& d) {
    if (isMacos(t))
        d.error("KOMPOU0005", what, what + " needs the macOS targets: this kompou is built without them",
                "Use a kompou built with the CMake option KOMPOU_MACOS_TARGETS, which is ON by default and in the releases\n"
                "(docs/macos.md#a-kompou-without-the-macos-targets).");
    else
        d.error("KOMPOU0005", what, what + " needs the Linux targets, which are experimental: this kompou is built without them",
                "Build kompou with the CMake option KOMPOU_LINUX_TARGETS=ON, which is OFF by default and in the releases\n"
                "(docs/linux.md#enabling-the-linux-targets).");
}

BuildResult runBuild(const BuildRequest& request, Diagnostics& d, const Log& log) {
    BuildResult result;
    if (!hasTarget(request.target)) {
        refuseTarget(std::string("--target ") + targetName(request.target), request.target, d);
        return result;
    }
    Evaluated ev;
    if (!evaluate(request, d, log, result, ev)) return result;
    if (request.target == Target::Msi) buildWindowsInstaller(ev, result, d, log);
#if KOMPOU_MACOS_TARGETS
    if (isMacos(request.target)) buildMacos(ev, result, d, log);
#endif
#if KOMPOU_LINUX_TARGETS
    if (isLinux(request.target)) buildLinux(ev, result, d, log);
#endif
    return result;
}

} // namespace kompou::pipeline
