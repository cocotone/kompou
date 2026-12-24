#include "cli/Commands.h"

#include "core/Diagnostics.h"
#include "core/Text.h"
#include "core/Uuid.h"
#include "msi/Compare.h"
#include "msi/Dump.h"
#include "msi/Import.h"
#include "msi/Inspect.h"
#include "msi/Preview.h"
#include "msi/Validate.h"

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

const char* kUsage = R"(kompou - build Windows Installer (.msi) packages from TypeScript (and macOS packages, --target)

usage:
  kompou init [dir] [--target msi|pkg|dmg] [--force] [--types-only]
                                                       scaffold installer.ts, msi.d.ts, tsconfig.json, package.json;
                                                       installer.ts builds as every target, or as the one given
  kompou init [dir] --practice <id|file> [--set <parameter>=<value>]... [--lang en|ja]
                                                       the same, with an installer.ts made from a practice
  kompou build [installer.ts] [-o out.msi] [options]   build a package
  kompou stage [installer.ts] -o <dir>                 copy the files to sign into a staging folder
  kompou sign --stage payload <dir> --signing <file>   sign the staged files
  kompou sign --stage msi <package.msi> --signing <file> [--payload <dir>]
                                                       sign the external cabinets and the package
  kompou sign --stage pkg <package.pkg> --signing <file>
                                                       sign the macOS package and notarize it
  kompou strings <culture> [-o file]                   write (or complete) a strings file for a culture
  kompou validate <package.msi> [--cub darice.cub]     run ICE validation
  kompou dump <package.msi> [-o tables.json] [--all]   dump all tables as JSON
  kompou diff <old.msi> <new.msi> [--all]              compare two packages and check the upgrade
  kompou preview <package.msi> [-o dir] [options]      render the installer dialogs as SVG
  kompou inspect <package.msi> [-o report.json] [...]  report what the package does to the system
  kompou import <package.msi> [-o installer.ts]        turn a package into a definition and its files
  kompou practices [add|remove <path>] [--json]        list the practices (how a kind of product is installed),
                                                       or use your own from a file or folder (see practices options)
  kompou targets [--json]                              list what build --target takes and whether this kompou
                                                       can build it
  kompou guid [count]                                  print new GUIDs
  kompou --version

build options:
  -o, --out <file>          output package (default: <entry name>.msi, .pkg or .dmg next to the entry)
  --target msi|pkg|dmg      what to build: a Windows Installer package (msi, the default), a macOS
                            installer package (pkg) or a macOS disk image with it (dmg); docs/macos.md
  --culture <name>[,...]    build for these cultures, e.g. ja-JP or en-US,de-DE (default: from
                            product.language, else en-US); {culture} in paths is replaced
  --strings <dir>           strings files <culture>.json (default: strings/ next to the entry)
  --dump-tables [file]      also write every table as JSON (default: <out>.tables.json)
  --dump-ir [file]          write the evaluated definition (IR) as JSON
  --validate                run ICE validation after building (errors fail the build)
  --cub <file>              ICE rules file (default: darice.cub from the Windows SDK)
  --esbuild <exe>           esbuild executable (default: node_modules or PATH)
  --cahost <dll>            custom action host DLL (default: embedded in kompou.exe)
  --baseline <old.msi>      check that the package upgrades the previous release cleanly
  --signing <file>          sign with signing.json: the files of the package, then the external
                            cabinets, then the package (see docs/signing.md)
  --staging <dir>           keep the signed copies of the files in this folder
  --payload <dir>           build from a staging folder signed by `kompou sign --stage payload`
  --dry-run                 print which files would be signed and why the others are not
  --json-diagnostics        print diagnostics as JSON lines

preview options:
  -o, --out <dir>           output directory (default: <package>-preview next to the package)
  --dialog <name>           render only this dialog (repeatable)
  --state <state>           install (default), change, repair, remove or resume
  --set <Property=Value>    override a property before evaluating conditions (repeatable)
  --dpi <dpi>               lay the dialogs out for a display scale: 96 (100%, default), 120 (125%),
                            144 (150%) or 192 (200%); the pictures keep the 100% size

inspect options:
  -o, --out <file>          write the JSON report to a file (default: stdout)
  --scope <machine|user>    resolve paths for a per-machine or per-user installation
                            (default: what the package asks for)
  --set <Property=Value>    set a property, like msiexec PROPERTY=value (repeatable)

diff options:
  --all                     include _Validation and volatile summary fields
  --no-upgrade-check        only list differences

stage options:
  -o, --out <dir>           the staging folder (required); also --culture, --strings, --esbuild, --cahost
  --target msi|pkg          the payload of a Windows Installer package (default) or of a macOS package

sign options:
  --stage payload|msi|pkg   payload: sign the files of a staging folder; msi, pkg: sign a built package
                            (pkg: and notarize it when signing.json has "notarization")
  --signing <file>          signing.json: the signing tool, the key and the timestamp servers
  --payload <dir>           (msi) the staging folder the package was built from: also check the files
                            inside the package
  --dry-run                 print what would be signed

practices options:
  --path <file|folder>      also read these practices, before all others (repeatable)
  --json                    print the list as JSON
  Kompou's own practices come with it (practices/ next to the program). Yours are read first and take the place
  of one with the same id: --path, then KOMPOU_PRACTICE_PATH (paths separated by ; on Windows, : elsewhere),
  then the paths added with `kompou practices add`, then "Kompou Practices" in your Documents folder.

import options:
  -o, --out <file>          definition to write (default: <package name>/installer.ts); the files
                            go into files/, binary/, icons/ and streams/ next to it
  --force                   overwrite an existing definition
)";

using Args = ParsedArgs;

// Options that take a value; for --dump-tables/--dump-ir the value is optional.
const std::map<std::string, std::string> kAliases = {{"-o", "--out"}};
const std::vector<std::string> kValued = {"--out",     "--cub",     "--esbuild", "--cahost",  "--baseline", "--culture",
                                          "--strings", "--signing", "--staging", "--payload", "--stage",    "--target"};
const std::vector<std::string> kOptionalValued = {"--dump-tables", "--dump-ir"};

Args parse(const std::vector<std::string>& in, size_t start) {
    Args a;
    for (size_t i = start; i < in.size(); ++i) {
        std::string arg = in[i];
        if (auto al = kAliases.find(arg); al != kAliases.end()) arg = al->second;
        if (startsWith(arg, "--")) {
            std::string key = arg, value;
            bool hasValue = false;
            if (auto eq = arg.find('='); eq != std::string::npos) {
                key = arg.substr(0, eq);
                value = arg.substr(eq + 1);
                hasValue = true;
            }
            bool valued = std::find(kValued.begin(), kValued.end(), key) != kValued.end();
            bool optValued = std::find(kOptionalValued.begin(), kOptionalValued.end(), key) != kOptionalValued.end();
            if (!hasValue && valued && i + 1 < in.size()) {
                value = in[++i];
                hasValue = true;
            } else if (!hasValue && optValued && i + 1 < in.size() && !startsWith(in[i + 1], "-") &&
                       endsWith(toLowerAscii(in[i + 1]), ".json")) {
                value = in[++i];
                hasValue = true;
            }
            a.options[key] = hasValue ? std::optional<std::string>(value) : std::nullopt;
        } else {
            a.positional.push_back(arg);
        }
    }
    return a;
}

int finish(const Diagnostics& d, bool json) { return finishDiagnostics(d, json); }

int cmdValidate(const Args& a) {
    bool json = a.has("--json-diagnostics");
    if (a.positional.empty()) {
        fprintf(stderr, "usage: kompou validate <package.msi> [--cub darice.cub]\n");
        return 2;
    }
    Diagnostics d;
    auto cub = msi::locateDariceCub(a.get("--cub"), d);
    if (cub.empty()) return finish(d, json);
    try {
        auto msgs = msi::runIceValidation(a.positional[0], cub);
        std::set<std::string> ran;
        for (auto& m : msgs) ran.insert(m.ice);
        msi::iceToDiagnostics(msgs, d);
        if (a.has("--verbose"))
            for (auto& m : msgs) fprintf(stderr, "  %s [%d] %s\n", m.ice.c_str(), m.type, m.description.c_str());
        fprintf(stderr, "ICE validation with %s: %zu ICEs reported\n", cub.c_str(), ran.size());
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    printDiagnostics(d, json);
    fprintf(stderr, "ICE validation: %zu error(s), %zu warning(s)\n", d.count(Severity::Error), d.count(Severity::Warning));
    return d.hasErrors() ? 1 : 0;
}

int cmdDump(const Args& a) {
    if (a.positional.empty()) {
        fprintf(stderr, "usage: kompou dump <package.msi> [-o tables.json] [--all]\n");
        return 2;
    }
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
        return finish(d, false);
    }
    return 0;
}

int cmdDiff(const Args& a) {
    if (a.positional.size() != 2) {
        fprintf(stderr, "usage: kompou diff <old.msi> <new.msi> [--all] [--no-upgrade-check]\n");
        return 2;
    }
    Diagnostics d;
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

int cmdImport(const Args& a) {
    bool json = a.has("--json-diagnostics");
    if (a.positional.size() != 1) {
        fprintf(stderr, "usage: kompou import <package.msi> [-o installer.ts] [--force]\n");
        return 2;
    }
    msi::ImportOptions opt;
    opt.msiPath = a.positional[0];
    opt.outPath = a.has("--out") ? a.get("--out") : (fs::u8path(a.positional[0]).stem() / "installer.ts").u8string();
    opt.force = a.has("--force");
    Diagnostics d;
    msi::ImportReport rep;
    if (msi::importPackage(opt, rep, d)) {
        printf("imported %s -> %s\n", opt.msiPath.c_str(), opt.outPath.c_str());
        printf("  %zu directories, %zu features, %zu components, %zu files\n", rep.directories, rep.features, rep.components,
               rep.files);
        if (rep.missingFiles) printf("  %zu file(s) not extracted (see the warnings)\n", rep.missingFiles);
        if (rep.sequenceEntries) printf("  sequences: %zu actions at their original numbers\n", rep.sequenceEntries);
        if (!rep.rawTables.empty()) {
            std::string list;
            for (auto& [t, n] : rep.rawTables) list += (list.empty() ? "" : ", ") + t + " (" + std::to_string(n) + ")";
            printf("  tables, rows kept as they are: %s\n", list.c_str());
        }
        if (!rep.notes.empty()) {
            printf("not carried over exactly (also listed at the top of the definition):\n");
            for (auto& n : rep.notes) printf("  - %s\n", n.c_str());
        }
        printf("next: compare a rebuild with the original:\n  kompou build \"%s\" -o rebuilt.msi\n  kompou diff \"%s\" rebuilt.msi\n",
               opt.outPath.c_str(), opt.msiPath.c_str());
    }
    return finish(d, json);
}

int cmdPreview(const std::vector<std::string>& in) {
    const char* usage =
        "usage: kompou preview <package.msi> [-o dir] [--dialog Name]... [--state install|change|repair|remove|resume]\n"
        "                     [--set Property=Value]... [--dpi 96|120|144|192]\n";
    std::string package, outDir, state = "install";
    msi::PreviewOptions opt;
    for (size_t i = 1; i < in.size(); ++i) {
        std::string arg = in[i], value;
        auto take = [&]() -> bool {
            if (auto eq = arg.find('='); eq != std::string::npos && startsWith(arg, "--")) {
                value = arg.substr(eq + 1);
                arg = arg.substr(0, eq);
                return true;
            }
            if (i + 1 >= in.size()) return false;
            value = in[++i];
            return true;
        };
        if (arg == "-o" || startsWith(arg, "--out")) {
            if (!take()) return fputs(usage, stderr), 2;
            outDir = value;
        } else if (startsWith(arg, "--dialog")) {
            if (!take()) return fputs(usage, stderr), 2;
            opt.dialogs.push_back(value);
        } else if (startsWith(arg, "--state")) {
            if (!take()) return fputs(usage, stderr), 2;
            state = toLowerAscii(value);
        } else if (startsWith(arg, "--dpi")) {
            if (!take()) return fputs(usage, stderr), 2;
            opt.dpi = std::atoi(value.c_str());
        } else if (arg == "--set") {
            if (i + 1 >= in.size()) return fputs(usage, stderr), 2;
            std::string kv = in[++i];
            auto eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) return fputs(usage, stderr), 2;
            opt.properties[kv.substr(0, eq)] = kv.substr(eq + 1);
        } else if (startsWith(arg, "-")) {
            fprintf(stderr, "kompou preview: unknown option '%s'\n%s", arg.c_str(), usage);
            return 2;
        } else if (package.empty()) {
            package = arg;
        } else {
            return fputs(usage, stderr), 2;
        }
    }
    if (package.empty()) return fputs(usage, stderr), 2;

    // The state sets the properties the dialog conditions look at; --set wins.
    std::map<std::string, std::string> stateProps;
    if (!msi::previewStateProperties(state, stateProps)) {
        fprintf(stderr, "kompou preview: unknown state '%s'\n%s", state.c_str(), usage);
        return 2;
    }
    for (auto& [k, v] : stateProps) opt.properties.emplace(k, v);

    fs::path pkg = fs::u8path(package);
    fs::path dir = outDir.empty() ? pkg.parent_path() / (pkg.stem().u8string() + "-preview") : fs::u8path(outDir);
    try {
        auto previews = msi::renderDialogPreviews(package, opt);
        fs::create_directories(dir);
        for (auto& p : previews) {
            std::ofstream f(dir / fs::u8path(p.name + ".svg"), std::ios::binary);
            f << p.svg;
        }
        std::ofstream html(dir / "index.html", std::ios::binary);
        html << msi::previewIndexHtml(pkg.filename().u8string(), state, previews);
        fprintf(stderr, "kompou preview: %zu dialog(s) -> %s\n", previews.size(), (dir / "index.html").u8string().c_str());
    } catch (const FatalError& e) {
        Diagnostics d;
        d.add(e.diag);
        return finish(d, false);
    }
    return 0;
}

int cmdInspect(const std::vector<std::string>& in) {
    const char* usage = "usage: kompou inspect <package.msi> [-o report.json] [--scope machine|user] [--set Property=Value]...\n";
    std::string package, out;
    msi::InspectOptions opt;
    for (size_t i = 1; i < in.size(); ++i) {
        std::string arg = in[i], value;
        auto take = [&]() -> bool {
            if (auto eq = arg.find('='); eq != std::string::npos && startsWith(arg, "--")) {
                value = arg.substr(eq + 1);
                arg = arg.substr(0, eq);
                return true;
            }
            if (i + 1 >= in.size()) return false;
            value = in[++i];
            return true;
        };
        if (arg == "-o" || startsWith(arg, "--out")) {
            if (!take()) return fputs(usage, stderr), 2;
            out = value;
        } else if (startsWith(arg, "--scope")) {
            if (!take()) return fputs(usage, stderr), 2;
            opt.scope = toLowerAscii(value);
            if (opt.scope != "machine" && opt.scope != "user") {
                fprintf(stderr, "kompou inspect: unknown scope '%s'\n%s", value.c_str(), usage);
                return 2;
            }
        } else if (arg == "--set") {
            if (i + 1 >= in.size()) return fputs(usage, stderr), 2;
            std::string kv = in[++i];
            auto eq = kv.find('=');
            if (eq == std::string::npos || eq == 0) return fputs(usage, stderr), 2;
            opt.properties[kv.substr(0, eq)] = kv.substr(eq + 1);
        } else if (startsWith(arg, "-")) {
            fprintf(stderr, "kompou inspect: unknown option '%s'\n%s", arg.c_str(), usage);
            return 2;
        } else if (package.empty()) {
            package = arg;
        } else {
            return fputs(usage, stderr), 2;
        }
    }
    if (package.empty()) return fputs(usage, stderr), 2;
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

int dispatch(const std::vector<std::string>& args) {
    if (args.empty() || args[0] == "help" || args[0] == "--help" || args[0] == "-h") {
        fputs(kUsage, stdout);
        return args.empty() ? 2 : 0;
    }
    if (args[0] == "--version" || args[0] == "-v") {
        printf("kompou %s\n", KOMPOU_VERSION);
        return 0;
    }
    const std::string& cmd = args[0];
    if (cmd == "build") return cmdBuild(parse(args, 1));
    if (cmd == "init") {
        // From a practice: --set is given once per parameter, which parse() does not keep.
        for (const auto& arg : args)
            if (arg == "--practice" || startsWith(arg, "--practice=")) return cmdInitFromPractice(args);
        return cmdInit(parse(args, 1));
    }
    if (cmd == "strings") return cmdStrings(parse(args, 1));
    if (cmd == "stage") return cmdStage(parse(args, 1));
    if (cmd == "sign") return cmdSign(parse(args, 1));
    if (cmd == "validate") return cmdValidate(parse(args, 1));
    if (cmd == "dump") return cmdDump(parse(args, 1));
    if (cmd == "diff") return cmdDiff(parse(args, 1));
    if (cmd == "guid") return cmdGuid(parse(args, 1));
    if (cmd == "preview") return cmdPreview(args);
    if (cmd == "inspect") return cmdInspect(args);
    if (cmd == "import") return cmdImport(parse(args, 1));
    if (cmd == "practices") return cmdPractices(args);
    if (cmd == "targets") return cmdTargets(args);
    fprintf(stderr, "kompou: unknown command '%s'\n\n%s", cmd.c_str(), kUsage);
    return 2;
}

} // namespace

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
