// `kompou build`: installer.ts -> IR -> .msi (+ optional table dump / ICE validation), or with
// --target pkg / dmg a macOS installer package or disk image, with --target deb / rpm a Linux package.
// The pipeline itself is in pipeline/BuildPipeline.cpp (shared with kompou-gui).
//
// `--culture de-DE,fr-FR` builds one package per culture. Paths may contain "{culture}";
// without it, "-<culture>" is added before the extension when more than one culture is built.
#include "cli/Commands.h"

#include "core/Diagnostics.h"
#include "core/Text.h"
#include "ir/Localization.h"
#include "pipeline/BuildPipeline.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::cli {

namespace {

/// "out.msi" -> "out-{culture}.msi", "x.msi.tables.json" -> "x-{culture}.msi.tables.json".
std::string perCulture(const std::string& path) {
    if (path.empty() || path.find("{culture}") != std::string::npos) return path;
    auto p = fs::u8path(path);
    auto name = p.filename().u8string();
    std::string suffix = p.extension().u8string();
    for (const char* s : {".msi.tables.json", ".tables.json", ".ir.json"})
        if (endsWith(toLowerAscii(name), s) && name.size() > strlen(s)) {
            suffix = name.substr(name.size() - strlen(s));
            break;
        }
    name = name.substr(0, name.size() - suffix.size()) + "-{culture}" + suffix;
    return (p.parent_path() / fs::u8path(name)).u8string();
}

} // namespace

int cmdBuild(const ParsedArgs& a) {
    bool json = a.has("--json-diagnostics");
    std::string entry = a.positional.empty() ? "installer.ts" : a.positional[0];
    std::error_code ec;
    auto entryPath = fs::absolute(fs::u8path(entry), ec);

    pipeline::BuildRequest req;
    if (a.has("--target")) {
        auto name = a.get("--target");
        auto target = pipeline::parseTarget(name);
        if (!target) {
            Diagnostics d;
            d.error("KOMPOU0003", "--target", "unknown target '" + name + "'",
                    "Use --target msi (a Windows Installer package, the default), pkg (a macOS installer package),\n"
                    "dmg (a macOS disk image with the installer package), deb (a package for Debian and Ubuntu) or\n"
                    "rpm (a package for Fedora, RHEL and openSUSE).");
            return finishDiagnostics(d, json);
        }
        req.target = *target;
    }
    if (req.target != pipeline::Target::Msi) {
        // What only a Windows Installer package has. A .pkg and a .dmg are signed with --signing
        // (docs/signing.md#macos-packages).
        Diagnostics d;
        for (const char* option : {"--validate", "--cub", "--baseline", "--dump-tables", "--cahost"}) {
            if (!a.has(option)) continue;
            d.error("KOMPOU0004", option, std::string(option) + " is for Windows Installer packages only",
                    std::string("Leave it out of the --target ") + pipeline::targetName(req.target) +
                        " build; build the .msi with it (--target msi, the default).");
        }
        // An .rpm is signed as a whole, so that it has no payload to stage; a .deb is not signed.
        if (pipeline::isLinux(req.target))
            for (const char* option : {"--signing", "--dry-run", "--staging", "--payload"}) {
                const bool rpm = req.target == pipeline::Target::Rpm;
                if (!a.has(option) || (rpm && (!strcmp(option, "--signing") || !strcmp(option, "--dry-run")))) continue;
                d.error("KOMPOU0004", option, std::string(option) + " is not for " + aPackage(pipeline::targetName(req.target)),
                        rpm ? "Leave it out: --signing signs the .rpm as a whole, and not the files in it (docs/linux.md#signing)."
                            : "Leave it out: Kompou does not sign a .deb (docs/linux.md#signing).");
            }
        if (d.hasErrors()) return finishDiagnostics(d, json);
    }
    const std::string extension = std::string(".") + pipeline::targetName(req.target);
    req.entry = entryPath.u8string();
    req.outputPath = a.get("--out");
    req.esbuildPath = a.get("--esbuild");
    req.caHostDll = a.get("--cahost");
    req.baselinePath = a.get("--baseline");
    req.signingConfig = a.get("--signing");
    req.stagingDir = a.get("--staging");
    req.payloadDir = a.get("--payload");
    req.dryRun = a.has("--dry-run");
    req.validate = a.has("--validate");
    req.cubPath = a.get("--cub");
    req.stringsDir = a.get("--strings");
    if (a.has("--dump-ir"))
        req.dumpIrPath = a.get("--dump-ir", (entryPath.parent_path() / (entryPath.stem().u8string() + ".ir.json")).u8string());
    if (a.has("--dump-tables")) {
        // The default name follows the output path, which the pipeline resolves the same way.
        std::string out = req.outputPath.empty()
                              ? (entryPath.parent_path() / (entryPath.stem().u8string() + ".msi")).u8string()
                              : fs::absolute(fs::u8path(req.outputPath), ec).u8string();
        req.dumpTablesPath = a.get("--dump-tables", out + ".tables.json");
    }

    std::vector<std::string> cultures;
    for (auto& c : split(a.get("--culture"), ','))
        if (!c.empty()) cultures.push_back(c);
    if (cultures.empty()) cultures.push_back({});
    if (cultures.size() > 1) {
        if (req.outputPath.empty())
            req.outputPath = (entryPath.parent_path() / (entryPath.stem().u8string() + extension)).u8string();
        for (auto* p : {&req.outputPath, &req.dumpTablesPath, &req.dumpIrPath}) *p = perCulture(*p);
    }

    Diagnostics d;
    for (auto& culture : cultures) {
        auto r = req;
        r.culture = culture;
        try {
            pipeline::runBuild(r, d, [](const std::string& line) { fprintf(stderr, "%s\n", line.c_str()); });
        } catch (const FatalError& e) {
            d.add(e.diag);
        }
    }
    return finishDiagnostics(d, json);
}

int cmdStrings(const ParsedArgs& a) {
    bool json = a.has("--json-diagnostics");
    if (a.positional.empty()) return usageError("strings", "give a culture, e.g. de-DE");
    std::string out = a.get("--out");
    std::string existing;
    std::error_code ec;
    if (!out.empty() && fs::is_regular_file(fs::u8path(out), ec)) {
        std::ifstream f(fs::u8path(out), std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        existing = ss.str();
        if (startsWith(existing, "\xEF\xBB\xBF")) existing = existing.substr(3);
    }
    Diagnostics d;
    int added = 0;
    std::string text = ir::stringFileTemplate(a.positional[0], existing, added, d);
    if (d.hasErrors()) return finishDiagnostics(d, json);
    if (out.empty()) {
        fwrite(text.data(), 1, text.size(), stdout);
        return finishDiagnostics(d, json);
    }
    auto parent = fs::absolute(fs::u8path(out), ec).parent_path();
    fs::create_directories(parent, ec);
    std::ofstream f(fs::u8path(out), std::ios::binary);
    f << text;
    if (!f) {
        d.error("KOMPOU0302", out, "could not write the strings file", "Check the path and that the file is not read-only.");
        return finishDiagnostics(d, json);
    }
    fprintf(stderr, "%s %s (%d text(s) added%s)\n", existing.empty() ? "wrote" : "updated", out.c_str(), added,
            ir::builtinTextLanguage(a.positional[0]).empty() && added ? ", to translate" : "");
    return finishDiagnostics(d, json);
}

} // namespace kompou::cli
