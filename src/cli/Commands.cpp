#include "cli/Commands.h"

#include "core/Diagnostics.h"
#include "core/FileKind.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "msi/Compare.h"
#include "msi/Dump.h"
#include "msi/Import.h"
#include "msi/Inspect.h"
#include "msi/Preview.h"
#include "msi/Validate.h"
#if KOMPOU_MACOS_IMPORT
#include "pkg/Compare.h"
#include "pkg/Import.h"
#endif
#if KOMPOU_LINUX_TARGETS
#include "linuxpkg/Compare.h"
#include "linuxpkg/Import.h"
#endif

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <map>
#include <algorithm>
#include <optional>
#include <set>

namespace fs = std::filesystem;

namespace kompou::cli {

namespace {

using Args = ParsedArgs;

int finish(const Diagnostics& d, bool json) { return finishDiagnostics(d, json); }

int cmdValidate(const Args& a) {
    bool json = a.has("--json-diagnostics");
    if (a.positional.empty()) return usageError("validate", "give the package to validate");
    Diagnostics d;
    auto cub = msi::locateDariceCub(a.get("--cub"), d);
    if (cub.empty()) return finish(d, json);
    try {
        auto msgs = msi::runIceValidation(a.positional[0], cub);
        std::set<std::string> ran;
        for (auto& m : msgs) ran.insert(m.ice);
        msi::iceToDiagnostics(msgs, d);
        if (a.has("--verbose"))
            for (auto& m : msgs) fprintf(stderr, "  %s [%d] %s\n", m.ice.c_str(), m.type, printable(m.description).c_str());
        fprintf(stderr, "ICE validation with %s: %zu ICEs reported\n", cub.c_str(), ran.size());
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    printDiagnostics(d, json);
    fprintf(stderr, "ICE validation: %zu error(s), %zu warning(s)\n", d.count(Severity::Error), d.count(Severity::Warning));
    return d.hasErrors() ? 1 : 0;
}

int cmdDump(const Args& a) {
    if (a.positional.empty()) return usageError("dump", "give the package to dump");
    try {
        msi::DumpOptions opt;
        opt.includeValidation = a.has("--all");
        opt.includeVolatile = a.has("--all");
        auto json = msi::dumpTablesJson(a.positional[0], opt);
        if (a.has("--out")) {
            std::ofstream f(fs::u8path(a.get("--out")), std::ios::binary);
            f << json;
        } else {
            fwrite(json.data(), 1, json.size(), stdout);
        }
    } catch (const FatalError& e) {
        Diagnostics d;
        d.add(e.diag);
        return finish(d, a.has("--json-diagnostics"));
    }
    return 0;
}

bool isMacosPackage(FileKind kind) { return kind == FileKind::Pkg || kind == FileKind::Dmg; }
bool isLinuxPackage(FileKind kind) { return kind == FileKind::Deb || kind == FileKind::Rpm; }

/// KOMPOU0005: `what` needs code that this kompou was built without. `option`: that of CMake; `page`: where it is described.
[[maybe_unused]] void refusePackage(const std::string& what, const std::string& path, const std::string& option, const std::string& page, Diagnostics& d) {
    d.error("KOMPOU0005", path, what + " is experimental, and this kompou is built without it",
            "Build kompou with the CMake option " + option + "=ON, which is OFF by default and in the releases\n(" + page + ").");
}

#if KOMPOU_MACOS_IMPORT
/// `kompou diff` when one of the files, or both, is a .pkg or .dmg (pkg/Compare.h).
void diffMacos(const Args& a, FileKind first, FileKind second, Diagnostics& d) {
    if (first != second) {
        const auto& other = a.positional[isMacosPackage(first) ? 1 : 0];
        std::error_code ec;
        if (!fs::exists(fs::u8path(other), ec))
            d.error("KOMPOU6020", other, "there is no such file", "Give two complete installer packages (.pkg).");
        else
            d.error("KOMPOU6021", other, "the two files are not packages of the same kind", "Compare a .msi with a .msi, and a .pkg with a .pkg.");
        return;
    }
    if (first == FileKind::Dmg) {
        d.error("KOMPOU6020", a.positional[0], "kompou diff does not compare disk images",
                "Compare the .pkg files that they hold: open the images and copy the packages out.");
        return;
    }
    if (pkg::PackageDiff diff; pkg::diffPackages(a.positional[0], a.positional[1], diff, d))
        fwrite(diff.text.data(), 1, diff.text.size(), stdout);
}
#else
void refuseMacosPackage(const std::string& what, const std::string& path, Diagnostics& d) {
    refusePackage(what, path, "KOMPOU_MACOS_IMPORT", "docs/macos.md#enabling-the-import", d);
}
#endif

#if KOMPOU_LINUX_TARGETS
/// `kompou diff` when one of the files, or both, is a .deb or .rpm, and none is a .pkg or .dmg (linuxpkg/Compare.h).
void diffLinux(const Args& a, FileKind first, FileKind second, Diagnostics& d) {
    if (first != second) {
        const auto& other = a.positional[isLinuxPackage(first) ? 1 : 0];
        std::error_code ec;
        if (!fs::exists(fs::u8path(other), ec))
            d.error("KOMPOU6020", other, "there is no such file", "Give two complete packages, both .deb or both .rpm.");
        else
            d.error("KOMPOU6021", other, "the two files are not packages of the same kind", "Compare a .deb with a .deb, and an .rpm with an .rpm.");
        return;
    }
    if (PackageDiff diff; linuxpkg::diffPackages(a.positional[0], a.positional[1], diff, d))
        fwrite(diff.text.data(), 1, diff.text.size(), stdout);
}
#else
void refuseLinuxPackage(const std::string& what, const std::string& path, Diagnostics& d) {
    refusePackage(what, path, "KOMPOU_LINUX_TARGETS", "docs/linux.md#enabling-the-linux-targets", d);
}
#endif

int cmdDiff(const Args& a) {
    if (a.positional.size() != 2) return usageError("diff", "give the two packages to compare");
    Diagnostics d;
    const auto first = fileKind(a.positional[0]), second = fileKind(a.positional[1]);
    if (isMacosPackage(first) || isMacosPackage(second)) {
#if KOMPOU_MACOS_IMPORT
        diffMacos(a, first, second, d);
#else
        refuseMacosPackage("comparing macOS packages (.pkg)", a.positional[isMacosPackage(first) ? 0 : 1], d);
#endif
        return finish(d, a.has("--json-diagnostics"));
    }
    if (isLinuxPackage(first) || isLinuxPackage(second)) {
#if KOMPOU_LINUX_TARGETS
        diffLinux(a, first, second, d);
#else
        refuseLinuxPackage("comparing Linux packages (.deb, .rpm)", a.positional[isLinuxPackage(first) ? 0 : 1], d);
#endif
        return finish(d, a.has("--json-diagnostics"));
    }
    try {
        msi::DumpOptions opt;
        opt.includeValidation = a.has("--all");
        opt.includeVolatile = a.has("--all");
        auto previous = msi::readSnapshot(a.positional[0], opt);
        auto current = msi::readSnapshot(a.positional[1], opt);
        auto diff = msi::diffSnapshots(previous, current);
        fwrite(diff.text.data(), 1, diff.text.size(), stdout);
        if (!a.has("--no-upgrade-check")) msi::checkUpgrade(previous, current, d);
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    return finish(d, a.has("--json-diagnostics"));
}

#if KOMPOU_MACOS_IMPORT
/// `kompou import` of a .pkg or .dmg (pkg/Import.h).
int importMacos(const Args& a, const std::string& outPath) {
    pkg::ImportOptions opt;
    opt.packagePath = a.positional[0];
    opt.outPath = outPath;
    opt.force = a.has("--force");
    if (a.has("--uninstaller")) opt.uninstallerPath = a.get("--uninstaller");
    Diagnostics d;
    pkg::ImportReport rep;
    if (pkg::importPackage(opt, rep, d)) {
        const char* target = rep.diskImage ? "dmg" : "pkg";
        printf("imported %s -> %s\n", opt.packagePath.c_str(), opt.outPath.c_str());
        printf("  %zu directories, %zu features, %zu components, %zu files\n", rep.directories, rep.features, rep.components, rep.files);
        if (!rep.uninstaller.empty()) printf("  the uninstaller: %s\n", printable(rep.uninstaller).c_str());
        if (!rep.notes.empty()) {
            printf("not carried over exactly (also listed at the top of the definition):\n");
            for (auto& n : rep.notes) printf("  - %s\n", printable(n).c_str());
        }
        if (rep.otherTool.empty())
            printf("next: build it again with SOURCE_DATE_EPOCH=%lld in the environment, the time of the original:\n"
                   "  kompou build \"%s\" --target %s -o rebuilt.%s\n",
                   static_cast<long long>(rep.time), opt.outPath.c_str(), target, target);
        else
            printf("next: compare a rebuild with the original, which another tool built (%s):\n"
                   "  kompou build \"%s\" --target pkg -o rebuilt.pkg\n  kompou diff \"%s\" rebuilt.pkg\n",
                   printable(rep.otherTool).c_str(), opt.outPath.c_str(), rep.diskImage ? "<the .pkg on the disk image>" : opt.packagePath.c_str());
    }
    return finish(d, a.has("--json-diagnostics"));
}
#endif

#if KOMPOU_LINUX_TARGETS
/// `kompou import` of a .deb or .rpm (linuxpkg/Import.h).
int importLinux(const Args& a, const std::string& outPath) {
    linuxpkg::ImportOptions opt;
    opt.packagePath = a.positional[0];
    opt.outPath = outPath;
    opt.force = a.has("--force");
    Diagnostics d;
    linuxpkg::ImportReport rep;
    if (linuxpkg::importPackage(opt, rep, d)) {
        const char* target = rep.rpm ? "rpm" : "deb";
        printf("imported %s -> %s\n", opt.packagePath.c_str(), opt.outPath.c_str());
        printf("  %zu directories, %zu components, %zu files, %zu links\n", rep.directories, rep.components, rep.files, rep.links);
        printf("not carried over exactly (also listed at the top of the definition):\n");
        for (auto& n : rep.notes) printf("  - %s\n", printable(n).c_str());
        if (rep.otherTool.empty())
            printf("next: build it again with SOURCE_DATE_EPOCH=%lld in the environment, the time of the original:\n"
                   "  kompou build \"%s\" --target %s -o rebuilt.%s\n",
                   static_cast<long long>(rep.time), opt.outPath.c_str(), target, target);
        else
            printf("next: add what is missing, and build it. Another tool built the original (%s), so the bytes are others; see what differs:\n"
                   "  kompou build \"%s\" --target %s -o rebuilt.%s\n  kompou diff \"%s\" rebuilt.%s\n",
                   printable(rep.otherTool).c_str(), opt.outPath.c_str(), target, target, opt.packagePath.c_str(), target);
    }
    return finish(d, a.has("--json-diagnostics"));
}
#endif

int cmdImport(const Args& a) {
    bool json = a.has("--json-diagnostics");
    if (a.positional.empty()) return usageError("import", "give the package to import");
    const auto kind = fileKind(a.positional[0]);
    if (a.has("--uninstaller") && (kind == FileKind::Msi || kind == FileKind::Dmg || isLinuxPackage(kind))) return usageError("import", "--uninstaller goes with a .pkg only");
    msi::ImportOptions opt;
    opt.msiPath = a.positional[0];
    opt.outPath = a.has("--out") ? a.get("--out") : (fs::u8path(a.positional[0]).stem() / "installer.ts").u8string();
    opt.force = a.has("--force");
    Diagnostics d;
    // The folder beside the package can have come with it.
    if (!a.has("--out") && hasLinkBelow(fs::current_path(), fs::u8path(a.positional[0]).stem())) {
        d.error("KOMPOU8004", opt.outPath, "the output folder is a link", "Delete the link, or give the definition to write with -o.");
        return finish(d, json);
    }
    if (isMacosPackage(kind)) {
#if KOMPOU_MACOS_IMPORT
        return importMacos(a, opt.outPath);
#else
        refuseMacosPackage("importing macOS packages (.pkg, .dmg)", a.positional[0], d);
        return finish(d, json);
#endif
    }
    if (isLinuxPackage(kind)) {
#if KOMPOU_LINUX_TARGETS
        return importLinux(a, opt.outPath);
#else
        refuseLinuxPackage("importing Linux packages (.deb, .rpm)", a.positional[0], d);
        return finish(d, json);
#endif
    }
    msi::ImportReport rep;
    if (msi::importPackage(opt, rep, d)) {
        printf("imported %s -> %s\n", opt.msiPath.c_str(), opt.outPath.c_str());
        printf("  %zu directories, %zu features, %zu components, %zu files\n", rep.directories, rep.features, rep.components,
               rep.files);
        if (rep.missingFiles) printf("  %zu file(s) not extracted (see the warnings)\n", rep.missingFiles);
        if (rep.sequenceEntries) printf("  sequences: %zu actions at their original numbers\n", rep.sequenceEntries);
        if (!rep.rawTables.empty()) {
            std::string list;
            for (auto& [t, n] : rep.rawTables) list += (list.empty() ? "" : ", ") + printable(t) + " (" + std::to_string(n) + ")";
            printf("  tables, rows kept as they are: %s\n", list.c_str());
        }
        if (!rep.notes.empty()) {
            printf("not carried over exactly (also listed at the top of the definition):\n");
            for (auto& n : rep.notes) printf("  - %s\n", printable(n).c_str());
        }
        printf("next: compare a rebuild with the original:\n  kompou build \"%s\" -o rebuilt.msi\n  kompou diff \"%s\" rebuilt.msi\n",
               opt.outPath.c_str(), opt.msiPath.c_str());
    }
    return finish(d, json);
}

/// The --set Property=Value options of preview and inspect, into `properties`; false when one is not of that form.
bool readProperties(const Args& a, std::map<std::string, std::string>& properties, std::string& bad) {
    for (const auto& kv : a.all("--set")) {
        auto eq = kv.find('=');
        if (eq == std::string::npos || eq == 0) return bad = kv, false;
        properties[kv.substr(0, eq)] = kv.substr(eq + 1);
    }
    return true;
}

int cmdPreview(const Args& a) {
    if (a.positional.empty()) return usageError("preview", "give the package to preview");
    const std::string& package = a.positional[0];
    std::string outDir = a.get("--out"), state = toLowerAscii(a.get("--state", "install")), bad;
    msi::PreviewOptions opt;
    opt.dialogs = a.all("--dialog");
    if (a.has("--dpi")) opt.dpi = std::atoi(a.get("--dpi").c_str());
    if (!readProperties(a, opt.properties, bad)) return usageError("preview", "--set takes <Property=Value>, not '" + bad + "'");

    // The state sets the properties the dialog conditions look at; --set wins.
    std::map<std::string, std::string> stateProps;
    if (!msi::previewStateProperties(state, stateProps)) {
        return usageError("preview", "unknown state '" + state + "'");
    }
    for (auto& [k, v] : stateProps) opt.properties.emplace(k, v);

    fs::path pkg = fs::u8path(package);
    fs::path dir = outDir.empty() ? pkg.parent_path() / (pkg.stem().u8string() + "-preview") : fs::u8path(outDir);
    try {
        // The folder beside the package can have come with it.
        if (outDir.empty() && hasLinkBelow(pkg.parent_path().empty() ? fs::current_path() : pkg.parent_path(), dir.filename()))
            throw FatalError("KOMPOU7004", "the output folder " + dir.u8string() + " is a link", "Delete the link, or give a folder with -o.");
        auto previews = msi::renderDialogPreviews(package, opt);
        msi::writePreviews(dir.u8string(), pkg.filename().u8string(), state, previews);
        fprintf(stderr, "kompou preview: %zu dialog(s) -> %s\n", previews.size(), (dir / "index.html").u8string().c_str());
    } catch (const FatalError& e) {
        Diagnostics d;
        d.add(e.diag);
        return finish(d, false);
    }
    return 0;
}

int cmdInspect(const Args& a) {
    if (a.positional.empty()) return usageError("inspect", "give the package to inspect");
    const std::string& package = a.positional[0];
    std::string out = a.get("--out"), bad;
    msi::InspectOptions opt;
    if (a.has("--scope")) {
        opt.scope = toLowerAscii(a.get("--scope"));
        if (opt.scope != "machine" && opt.scope != "user") return usageError("inspect", "unknown scope '" + a.get("--scope") + "'");
    }
    if (!readProperties(a, opt.properties, bad)) return usageError("inspect", "--set takes <Property=Value>, not '" + bad + "'");
    try {
        std::error_code ec;
        auto json = msi::inspectPackageJson(fs::absolute(fs::u8path(package), ec).u8string(), opt) + "\n";
        if (!out.empty()) {
            std::ofstream f(fs::u8path(out), std::ios::binary);
            f << json;
            fprintf(stderr, "kompou inspect: wrote %s\n", out.c_str());
        } else {
            fwrite(json.data(), 1, json.size(), stdout);
        }
    } catch (const FatalError& e) {
        Diagnostics d;
        d.add(e.diag);
        return finish(d, false);
    }
    return 0;
}

int cmdGuid(const Args& a) {
    int n = a.positional.empty() ? 1 : std::max(1, std::atoi(a.positional[0].c_str()));
    for (int i = 0; i < n; ++i) printf("%s\n", formatGuid(uuidV4()).c_str());
    return 0;
}

} // namespace

int finishDiagnostics(const Diagnostics& d, bool json) {
    printDiagnostics(d, json);
    if (!json && (d.count(Severity::Error) || d.count(Severity::Warning)))
        fprintf(stderr, "%zu error(s), %zu warning(s)\n", d.count(Severity::Error), d.count(Severity::Warning));
    return d.hasErrors() ? 1 : 0;
}

namespace {

/// A command: how it is run, its help (`kompou <command> --help`; all of them make up `kompou --help`) and what it
/// takes. Everything else on its command line is an error, so that a misspelled --validate does not skip a check.
struct Command {
    const char* name;
    int (*run)(const Args&);
    size_t arguments;                         // how many arguments it takes besides options
    std::vector<std::string> flags;           // options without a value
    std::vector<std::string> valued;          // options with one
    std::vector<std::string> optionalValued;  // options with an optional one: the next argument when it is a .json file
    const char* usage;
    const char* options;
};

constexpr size_t kAnyNumber = size_t(-1);

const std::vector<Command>& commands() {
    static const std::vector<Command> kCommands = {
        {"init", cmdInit, 1, {"--force", "--types-only"}, {"--target", "--practice", "--set", "--lang"}, {},
         R"(  kompou init [dir] [--target msi|pkg|dmg|deb|rpm] [--force] [--types-only]
                                                       scaffold installer.ts, msi.d.ts, tsconfig.json, package.json;
                                                       installer.ts builds as every target, or as the one given
  kompou init [dir] --practice <id|file> [--set <parameter>=<value>]... [--lang en|ja] [--force]
                                                       the same, with an installer.ts made from a practice
)",
         R"(  --target <target>         write an installer.ts for this target alone: msi, pkg, dmg, deb or rpm (deb and
                            rpm: experimental)
  --force                   overwrite files that exist (msi.d.ts is always written)
  --types-only              write msi.d.ts only, e.g. after an upgrade of kompou
  --practice <id|file>      make installer.ts from this practice (`kompou practices` lists them)
  --set <param>=<value>     answer a parameter of the practice (repeatable); several values: --set formats=vst3,clap
  --lang en|ja              the language of the practice's comments (default: en)
)"},
        {"build", cmdBuild, 1, {"--validate", "--dry-run", "--json-diagnostics"},
         {"--out", "--target", "--culture", "--strings", "--cub", "--esbuild", "--cahost", "--baseline", "--signing", "--staging",
          "--payload"},
         {"--dump-tables", "--dump-ir"},
         R"(  kompou build [installer.ts] [-o out.msi] [options]   build a package
)",
         R"(  -o, --out <file>          output package (default: <entry name>.msi, .pkg, .dmg, .deb or .rpm next to
                            the entry)
  --target <target>         what to build: a Windows Installer package (msi, the default), a macOS
                            installer package (pkg), a macOS disk image with it (dmg; docs/macos.md)
                            or a package for Debian and Ubuntu (deb) or Fedora, RHEL and openSUSE (rpm);
                            deb and rpm are experimental, `kompou targets` shows whether this kompou has
                            them (docs/linux.md)
  --culture <name>[,...]    build for these cultures, e.g. ja-JP or en-US,de-DE (default: from
                            product.language, else en-US); {culture} in paths is replaced
  --strings <dir>           strings files <culture>.json (default: strings/ next to the entry)
  --dump-tables [file.json] also write every table as JSON (default: <out>.tables.json)
  --dump-ir [file.json]     write the evaluated definition (IR) as JSON
  --validate                run ICE validation after building (errors fail the build)
  --cub <file>              ICE rules file (default: darice.cub from the Windows SDK)
  --esbuild <exe>           esbuild executable (default: the first of the environment variable
                            KOMPOU_ESBUILD, node_modules of the project, the folder of kompou, node_modules
                            there or above, PATH)
  --cahost <dll>            custom action host DLL (default: embedded in kompou.exe)
  --baseline <old.msi>      check that the package upgrades the previous release cleanly
  --signing <file>          sign with signing.json: the files of the package, then the external
                            cabinets, then the package (see docs/signing.md); an .rpm as a whole
  --staging <dir>           keep the signed copies of the files in this folder
  --payload <dir>           build from a staging folder signed by `kompou sign --stage payload`
  --dry-run                 print which files would be signed and why the others are not
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"stage", cmdStage, 1, {"--json-diagnostics"}, {"--out", "--target", "--culture", "--strings", "--esbuild", "--cahost"}, {},
         R"(  kompou stage [installer.ts] -o <dir>                 copy the files to sign into a staging folder
)",
         R"(  -o, --out <dir>           the staging folder (required)
  --target msi|pkg          the payload of a Windows Installer package (default) or of a macOS package
  --culture, --strings, --esbuild, --cahost, --json-diagnostics    as for build
)"},
        {"sign", cmdSign, 1, {"--dry-run", "--json-diagnostics"}, {"--stage", "--signing", "--payload"}, {},
         R"(  kompou sign --stage payload <dir> --signing <file>   sign the staged files
  kompou sign --stage msi <package.msi> --signing <file> [--payload <dir>]
                                                       sign the external cabinets and the package
  kompou sign --stage pkg <package.pkg> --signing <file>
                                                       sign the macOS package and notarize it
  kompou sign --stage rpm <package.rpm> --signing <file>
                                                       sign the .rpm (experimental)
)",
         R"(  --stage payload|msi|pkg|rpm
                            payload: sign the files of a staging folder; msi, pkg, rpm: sign a built
                            package (pkg: and notarize it when signing.json has "notarization")
  --signing <file>          signing.json: the signing tool, the key and the timestamp servers
  --payload <dir>           (msi) the staging folder the package was built from: also check the files
                            inside the package
  --dry-run                 print what would be signed
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"strings", cmdStrings, 1, {"--json-diagnostics"}, {"--out"}, {},
         R"(  kompou strings <culture> [-o file]                   write (or complete) a strings file for a culture
)",
         R"(  -o, --out <file>          the strings file; texts it has are kept (default: print to stdout)
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"validate", cmdValidate, 1, {"--verbose", "--json-diagnostics"}, {"--cub"}, {},
         R"(  kompou validate <package.msi> [--cub darice.cub] [--verbose]
                                                       run ICE validation
)",
         R"(  --cub <file>              ICE rules file (default: darice.cub from the Windows SDK)
  --verbose                 also print the informational messages
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"dump", cmdDump, 1, {"--all", "--json-diagnostics"}, {"--out"}, {},
         R"(  kompou dump <package.msi> [-o tables.json] [--all]   dump all tables as JSON
)",
         R"(  -o, --out <file>          write to this file (default: stdout)
  --all                     include _Validation and the fields that change on every build
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"diff", cmdDiff, 2, {"--all", "--no-upgrade-check", "--json-diagnostics"}, {}, {},
         R"(  kompou diff <old.msi> <new.msi> [--all] [--no-upgrade-check]
                                                       compare two packages and check the upgrade
  kompou diff <old.pkg> <new.pkg>                      compare two macOS packages (experimental)
  kompou diff <old.deb> <new.deb>                      compare two Linux packages, .deb or .rpm (experimental)
)",
         R"(  --all                     (msi) include _Validation and volatile summary fields
  --no-upgrade-check        (msi) only list differences
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"preview", cmdPreview, 1, {}, {"--out", "--dialog", "--state", "--set", "--dpi"}, {},
         R"(  kompou preview <package.msi> [-o dir] [options]      render the installer dialogs as SVG
)",
         R"(  -o, --out <dir>           output directory (default: <package>-preview next to the package)
  --dialog <name>           render only this dialog (repeatable)
  --state <state>           install (default), change, repair, remove or resume
  --set <Property=Value>    override a property before evaluating conditions (repeatable)
  --dpi <dpi>               lay the dialogs out for a display scale: 96 (100%, default), 120 (125%),
                            144 (150%), 192 (200%) or any other from 72 to 480; the pictures keep the 100% size
)"},
        {"inspect", cmdInspect, 1, {}, {"--out", "--scope", "--set"}, {},
         R"(  kompou inspect <package.msi> [-o report.json] [...]  report what the package does to the system
)",
         R"(  -o, --out <file>          write the JSON report to a file (default: stdout)
  --scope <machine|user>    resolve paths for a per-machine or per-user installation
                            (default: what the package asks for)
  --set <Property=Value>    set a property, like msiexec PROPERTY=value (repeatable)
)"
#if !defined(_WIN32)
         // Read by the entry point of the ports (porting/common/src/cli/PosixMain.cpp).
         R"(  --target <name>           the Windows to resolve for: win11-x64 (default) or win11-arm64
)"
#endif
        },
        {"import", cmdImport, 1, {"--force", "--json-diagnostics"}, {"--out", "--uninstaller"}, {},
         R"(  kompou import <package.msi> [-o installer.ts]        turn a package into a definition and its files
  kompou import <package.pkg|image.dmg> [-o installer.ts] [--uninstaller <file>]
                                                       the same for a macOS package (experimental)
  kompou import <package.deb|package.rpm> [-o installer.ts]
                                                       the same for a Linux package (experimental)
)",
         R"(  -o, --out <file>          definition to write (default: <package name>/installer.ts); the files
                            go into folders next to it (files/, binary/, macos/, ...)
  --force                   overwrite an existing definition
  --uninstaller <file>      (pkg) the uninstaller of the package (default: Uninstall <name>.pkg next to it)
  --json-diagnostics        print diagnostics as JSON lines
)"},
        {"practices", cmdPractices, kAnyNumber, {"--json"}, {"--path"}, {},
         R"(  kompou practices [--path <file|folder>]... [--json]  list the practices (how a kind of product is installed)
  kompou practices add|remove <file|folder>...         use your own from these paths too, or stop using them
)",
         R"(  --path <file|folder>      also read these practices, before all others (repeatable)
  --json                    print the list as JSON
  Kompou's own practices come with it (practices/ next to the program). Yours are read first and take the place
  of one with the same id: --path, then KOMPOU_PRACTICE_PATH (paths separated by ; on Windows, : elsewhere),
  then the paths added with `kompou practices add`, then "Kompou Practices" in your Documents folder.
)"},
        {"targets", cmdTargets, 0, {"--json"}, {}, {},
         R"(  kompou targets [--json]                              list what build --target takes and whether this kompou
                                                       can build it
)",
         R"(  --json                    print the list as JSON
)"},
        {"guid", cmdGuid, 1, {}, {}, {},
         R"(  kompou guid [count]                                  print new GUIDs
)",
         ""},
    };
    return kCommands;
}

const Command* findCommand(const std::string& name) {
    for (const auto& c : commands())
        if (name == c.name) return &c;
    return nullptr;
}

void printHelp(FILE* out) {
    fputs("kompou - build Windows Installer (.msi) packages from TypeScript (and macOS packages, --target)\n\nusage:\n", out);
    for (const auto& c : commands()) fputs(c.usage, out);
    fputs("  kompou <command> --help                              the help of one command\n  kompou --version\n", out);
    for (const auto& c : commands())
        if (*c.options) fprintf(out, "\n%s options:\n%s", c.name, c.options);
}

void printHelp(const Command& c, FILE* out) {
    fprintf(out, "usage:\n%s", c.usage);
    if (*c.options) fprintf(out, "\noptions:\n%s", c.options);
}

bool contains(const std::vector<std::string>& list, const std::string& s) {
    return std::find(list.begin(), list.end(), s) != list.end();
}

/// ", did you mean '--validate'?" for an option close to one of the command's, else nothing.
std::string suggestion(const Command& c, const std::string& option) {
    std::string best;
    size_t bestDistance = std::max<size_t>(1, option.size() / 4) + 1;  // closer than this
    for (const auto* list : {&c.flags, &c.valued, &c.optionalValued})
        for (const auto& known : *list)
            if (size_t distance = editDistance(option, known); distance < bestDistance) bestDistance = distance, best = known;
    return best.empty() ? "" : ", did you mean '" + best + "'?";
}

/// Reads the arguments of the command (args[0] is its name) into `a`; what is wrong with them, or an empty text.
std::string parse(const Command& c, const std::vector<std::string>& args, Args& a) {
    for (size_t i = 1; i < args.size(); ++i) {
        const std::string& arg = args[i];
        if (arg.size() < 2 || arg[0] != '-') {
            if (a.positional.size() == c.arguments) return "unexpected argument '" + arg + "'";
            a.positional.push_back(arg);
            continue;
        }
        const size_t eq = startsWith(arg, "--") ? arg.find('=') : std::string::npos;
        const std::string name = arg == "-o" ? "--out" : arg.substr(0, eq);
        const bool more = i + 1 < args.size();
        std::optional<std::string> value;
        if (eq != std::string::npos) value = arg.substr(eq + 1);
        if (contains(c.valued, name)) {
            // "--out --validate" lacks the file; a value that starts with "-" is given as --out=-file.
            if (!value) {
                if (!more || (args[i + 1].size() > 1 && args[i + 1][0] == '-')) return arg + " needs a value";
                value = args[++i];
            }
        } else if (contains(c.optionalValued, name)) {
            if (!value && more && !startsWith(args[i + 1], "-") && endsWith(toLowerAscii(args[i + 1]), ".json")) value = args[++i];
        } else if (!contains(c.flags, name)) {
            return "unknown option '" + (arg == "-o" ? arg : name) + "'" + suggestion(c, name);
        } else if (value) {
            return name + " takes no value";
        }
        a.options[name] = value;
        if (value) a.values[name].push_back(*value);
    }
    return {};
}

int dispatch(const std::vector<std::string>& args) {
    auto isHelp = [](const std::string& s) { return s == "--help" || s == "-h"; };
    if (args.empty()) return printHelp(stdout), 2;
    if (args[0] == "--version" || args[0] == "-v") {
        printf("kompou %s\n", KOMPOU_VERSION);
        return 0;
    }
    const bool help = args[0] == "help" || isHelp(args[0]);
    if (help && args.size() == 1) return printHelp(stdout), 0;
    const std::string& name = help ? args[1] : args[0];
    const Command* c = findCommand(name);
    if (!c) {
        fprintf(stderr, "kompou: unknown command '%s'\n\n", name.c_str());
        printHelp(stderr);
        return 2;
    }
    if (help || std::any_of(args.begin() + 1, args.end(), isHelp)) return printHelp(*c, stdout), 0;
    Args a;
    if (std::string error = parse(*c, args, a); !error.empty()) return usageError(c->name, error);
    return c->run(a);
}

} // namespace

int usageError(const std::string& command, const std::string& message) {
    const Command* c = findCommand(command);
    fprintf(stderr, "kompou %s: %s\nusage:\n%s", command.c_str(), message.c_str(), c->usage);
    if (*c->options) fprintf(stderr, "`kompou %s --help` lists the options.\n", command.c_str());
    return 2;
}

int run(const std::vector<std::string>& args) {
    // Commands report their errors as diagnostics; an exception that escapes them is a bug, but it
    // must still end with a message instead of a silent crash.
    try {
        return dispatch(args);
    } catch (const std::exception& e) {
        Diagnostics d;
        d.error("KOMPOU9000", "", std::string("unexpected error: ") + e.what(),
                "This is likely a bug in Kompou; please report it with the command line and the input files.");
        printDiagnostics(d, false);
        return 1;
    }
}

} // namespace kompou::cli
