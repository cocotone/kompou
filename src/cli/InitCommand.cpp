// `kompou init [dir]`: scaffolds installer.ts, msi.d.ts, tsconfig.json, README.txt and package.json. The installer.ts
// builds as every target (.msi, .pkg, .dmg); with --target msi|pkg|dmg it is for that one alone.
// `kompou init [dir] --practice <id|file> --set <parameter>=<value>...`: the installer.ts made from a practice
// (practice/Generate.h) instead of the example one.
#include "cli/Commands.h"

#include "core/Text.h"
#include "core/Uuid.h"
#include "frontend/Frontend.h"
#include "pipeline/BuildPipeline.h"
#include "practice/Generate.h"

#include <filesystem>
#include <fstream>
#include <optional>

extern const unsigned char kompou_types_dts[];
extern const unsigned long long kompou_types_dts_size;

namespace fs = std::filesystem;

namespace kompou::cli {

namespace {

using pipeline::Target;

// What differs between the targets is filled in by exampleInstaller().
const char* kInstallerTemplate = R"(import { @IMPORTS@ } from "kompou";

@HOW_TO_BUILD@export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "@UPGRADE_CODE@", // @UPGRADE_CODE_NOTE@
  },
  directories: {
    INSTALLFOLDER: { parent: @PARENT@, name: "My App" },
  },
  features: {
    Main: { title: "My App" },
  },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "README.txt" },
  },
@MACOS@});
)";

const char* kBuildAll = R"(// Windows:  kompou build --validate      installer.msi, checked with the ICE rules (--validate works on Windows only)
// macOS:    kompou build --target pkg    installer.pkg and its uninstaller; --target dmg: a disk image with both
const mac = target() !== "msi";

)";

const char* kBuildMsi = R"(// Build:    kompou build installer.ts --dump-tables --validate    (--validate works on Windows only)
// Install:  msiexec /i installer.msi /l*v install.log
)";

const char* kBuildPkg = R"(// Build:    kompou build installer.ts --target pkg
// Install:  sudo installer -pkg installer.pkg -target /
)";

const char* kBuildDmg = R"(// Build:    kompou build installer.ts --target dmg
// Install:  open installer.dmg, then the package in it
)";

const char* kMacosSection = R"(  macos: {
    // Your own reverse-DNS name. Never change it after a release: macOS keeps the receipts under it.
    pkg: { identifier: "com.example.my-app" },
  },
)";

/// The example definition for one target, or for all of them (no target).
std::string exampleInstaller(std::optional<Target> target) {
    const bool msi = !target || *target == Target::Msi, mac = !target || *target != Target::Msi;
    std::string s = replaceAll(kInstallerTemplate, "@IMPORTS@", target ? "defineProduct" : "defineProduct, target");
    s = replaceAll(s, "@HOW_TO_BUILD@", !target                  ? kBuildAll
                                        : *target == Target::Msi ? kBuildMsi
                                        : *target == Target::Pkg ? kBuildPkg
                                                                 : kBuildDmg);
    s = replaceAll(s, "@UPGRADE_CODE@", formatGuid(uuidV4()));
    s = replaceAll(s, "@UPGRADE_CODE_NOTE@", msi ? "keep this GUID forever: it ties versions together"
                                                 : "a .msi of the product uses it; a .pkg does not");
    s = replaceAll(s, "@PARENT@", !target ? "mac ? \"MacApplicationSupportFolder\" : \"ProgramFiles64Folder\""
                                  : msi   ? "\"ProgramFiles64Folder\""
                                          : "\"MacApplicationSupportFolder\"");
    return replaceAll(s, "@MACOS@", mac ? kMacosSection : "");
}

/// The command that builds a definition for `target` on this machine.
std::string buildCommand(Target target) {
    if (target == Target::Msi) {
#if defined(_WIN32)
        return "kompou build --validate";
#else
        return "kompou build";  // ICE validation needs Windows Installer (KOMPOU5003)
#endif
    }
    std::string command = std::string("kompou build --target ") + pipeline::targetName(target);
    // A kompou without the macOS targets writes the definition, but cannot build it.
    if (!pipeline::kMacosTargets)
        command += ", with a kompou that has the macOS targets (KOMPOU_MACOS_TARGETS, docs/macos.md)";
    return command;
}

/// The target to build first on this machine from a definition for all of them.
constexpr Target hostTarget() {
#if defined(__APPLE__)
    if (pipeline::kMacosTargets) return Target::Pkg;
#endif
    return Target::Msi;
}

// esbuild compiles installer.ts (kompou build), TypeScript only type-checks it (npm run typecheck).
// esbuild is pinned exactly so that every machine and CI bundle with the same version.
const char* kPackageJson = R"({
  "name": "@NAME@",
  "private": true,
  "scripts": {
    "typecheck": "tsc -p ."
  },
  "devDependencies": {
    "esbuild": "@ESBUILD@",
    "typescript": "@TYPESCRIPT@"
  }
}
)";

// npm package names: lowercase, no spaces, at most 214 characters, not starting with . or _.
std::string packageName(const fs::path& dir) {
    std::error_code ec;
    auto abs = fs::absolute(dir, ec);
    std::string base = abs.filename().empty() ? abs.parent_path().filename().u8string() : abs.filename().u8string();
    std::string name;
    for (unsigned char c : base) {
        if (c >= 'A' && c <= 'Z') name += char(c - 'A' + 'a');
        else if ((c >= 'a' && c <= 'z') || (c >= '0' && c <= '9') || c == '-' || c == '.' || c == '_') name += char(c);
        else if (!name.empty() && name.back() != '-') name += '-';
    }
    while (!name.empty() && (name.front() == '.' || name.front() == '_' || name.front() == '-')) name.erase(0, 1);
    while (!name.empty() && name.back() == '-') name.pop_back();
    if (name.size() > 214) name.resize(214);
    return name.empty() ? "my-installer" : name;
}

bool writeIfMissing(const fs::path& p, const std::string& content, bool force) {
    std::error_code ec;
    if (fs::exists(p, ec) && !force) {
        fprintf(stderr, "skip   %s (exists; use --force to overwrite)\n", p.u8string().c_str());
        return false;
    }
    std::ofstream f(p, std::ios::binary);
    f << content;
    fprintf(stderr, "create %s\n", p.u8string().c_str());
    return true;
}

/// The project around installer.ts: msi.d.ts, tsconfig.json, package.json (and the README.txt the example one installs).
/// `build` is the command to build it, shown as the next step; `also`, when there is one, a line about other targets.
int scaffold(const fs::path& dir, const std::string& installerTs, bool exampleReadme, bool force, const std::string& build,
             const std::string& also = {}) {
    std::string dts(reinterpret_cast<const char*>(kompou_types_dts), size_t(kompou_types_dts_size));
    writeIfMissing(dir / "installer.ts", installerTs, force);
    writeIfMissing(dir / "msi.d.ts", dts, true);  // always refresh the types
    writeIfMissing(dir / "tsconfig.json", practice::kProjectTsconfig, force);
    if (exampleReadme) writeIfMissing(dir / "README.txt", "Installed by Kompou.\r\n", force);
    std::string pkg = replaceAll(kPackageJson, "@NAME@", packageName(dir));
    pkg = replaceAll(pkg, "@ESBUILD@", KOMPOU_ESBUILD_VERSION);
    pkg = replaceAll(pkg, "@TYPESCRIPT@", KOMPOU_TYPESCRIPT_VERSION);
    // An existing package.json is kept; it may not list esbuild yet.
    bool wrotePackageJson = writeIfMissing(dir / "package.json", pkg, force);
    std::string npmStep = wrotePackageJson
                              ? std::string("npm install")
                              : "npm install --save-dev esbuild@" + std::string(KOMPOU_ESBUILD_VERSION) + " typescript";

    // The release zip has esbuild.exe next to kompou.exe, so machines without Node.js build right away.
    // npm only pins esbuild in the project and adds the type check (npm run typecheck).
    auto esbuild = frontend::findEsbuild("", dir.u8string());
    if (!esbuild.empty()) {
        fprintf(stderr, "\nesbuild: %s\nnext: %s\n", esbuild.c_str(), build.c_str());
        if (!also.empty()) fprintf(stderr, "also: %s\n", also.c_str());
        fprintf(stderr, "optional, with Node.js: %s (pins esbuild in the project, adds npm run typecheck)\n",
                npmStep.c_str());
    } else {
        fprintf(stderr,
                "\nesbuild was not found. Put esbuild.exe next to kompou.exe (the release zip has it), or with Node.js:\n"
                "next: %s && %s\n",
                npmStep.c_str(), build.c_str());
        if (!also.empty()) fprintf(stderr, "also: %s\n", also.c_str());
    }
    return 0;
}

const char* kPracticeUsage =
    "usage: kompou init [dir] --practice <id|file> [--set <parameter>=<value>]... [--lang en|ja] [--force]\n"
    "       a choices parameter takes its values separated by commas: --set formats=vst3,clap\n";

/// The questions of a practice, as `kompou init --practice` prints them when answers are missing.
void printQuestions(const practice::Form& f) {
    fprintf(stderr, "\nthe parameters of %s (%s):\n", f.id.c_str(), f.titleEn.c_str());
    for (const auto& q : f.questions) {
        std::string line = "  " + q.id + "  " + q.titleEn;
        if (!q.values.empty()) line += "\n      " + std::string(q.type == "choices" ? "some of: " : "one of: ") + join(q.values, ", ");
        if (!q.defaults.empty()) line += "\n      default: " + join(q.defaults, ",");
        if (!q.example.empty()) line += "\n      e.g. " + q.example;
        if (!q.target.empty()) line += "\n      only with " + q.target;
        if (q.role == "targets")
            for (const auto& u : f.unsupported)
                line += "\n      not " + u.id + ": " + u.title + " is for " + (u.platformName.empty() ? "another platform" : u.platformName + " only") +
                        ", not in a Windows Installer package";
        if (!q.sourceUrl.empty()) line += "\n      look it up in " + q.sourceUrl;
        if (!q.noteEn.empty()) line += "\n      note: " + q.noteEn;
        fprintf(stderr, "%s\n", line.c_str());
    }
}

} // namespace

int cmdInit(const ParsedArgs& a) {
    std::optional<Target> target;
    if (a.has("--target")) {
        target = pipeline::parseTarget(a.get("--target"));
        if (!target) {
            Diagnostics d;
            d.error("KOMPOU0003", "--target", "unknown target '" + a.get("--target") + "'",
                    "Use --target msi, pkg or dmg for a definition of that package alone, or leave it out for one\n"
                    "definition that builds as all of them.");
            return finishDiagnostics(d, false);
        }
    }
    fs::path dir = a.positional.empty() ? fs::current_path() : fs::u8path(a.positional[0]);
    std::error_code ec;
    fs::create_directories(dir, ec);
    bool force = a.has("--force");
    if (a.has("--types-only")) {
        std::string dts(reinterpret_cast<const char*>(kompou_types_dts), size_t(kompou_types_dts_size));
        writeIfMissing(dir / "msi.d.ts", dts, true);
        return 0;
    }
    if (target) return scaffold(dir, exampleInstaller(target), true, force, buildCommand(*target));
    // An installer.ts that is there already is kept, and may be for Windows alone: nothing about the macOS targets then.
    if (!force && fs::exists(dir / "installer.ts", ec)) return scaffold(dir, "", true, force, buildCommand(Target::Msi));
    std::string also;
    if (pipeline::kMacosTargets)
        also = hostTarget() == Target::Msi ? "kompou build --target pkg (the macOS package, from the same installer.ts)"
                                           : "kompou build (the Windows Installer package, from the same installer.ts)";
    return scaffold(dir, exampleInstaller(target), true, force, buildCommand(hostTarget()), also);
}

int cmdInitFromPractice(const std::vector<std::string>& in) {
    // in[0] is "init".
    std::string practiceArg, lang = "en", dirArg;
    std::map<std::string, std::string> answers;
    bool force = false;
    for (size_t i = 1; i < in.size(); ++i) {
        std::string arg = in[i], value;
        auto valued = [&](const char* name) {
            std::string n = name;
            if (arg == n && i + 1 < in.size()) return value = in[++i], true;
            if (startsWith(arg, n + "=")) return value = arg.substr(n.size() + 1), true;
            return false;
        };
        if (valued("--practice")) {
            practiceArg = value;
        } else if (valued("--lang")) {
            lang = value;
        } else if (valued("--set")) {
            size_t eq = value.find('=');
            if (eq == std::string::npos || eq == 0) {
                fprintf(stderr, "kompou init: --set takes <parameter>=<value>, not '%s'\n%s", value.c_str(), kPracticeUsage);
                return 2;
            }
            answers[value.substr(0, eq)] = value.substr(eq + 1);
        } else if (arg == "--force") {
            force = true;
        } else if (startsWith(arg, "-") || !dirArg.empty()) {
            fprintf(stderr, "kompou init: unknown argument '%s'\n%s", arg.c_str(), kPracticeUsage);
            return 2;
        } else {
            dirArg = arg;
        }
    }
    if (practiceArg.empty() || (lang != "en" && lang != "ja")) return fputs(kPracticeUsage, stderr), 2;
    std::string error;
    std::string file = practice::findPractice(practiceArg, error);
    if (file.empty()) {
        fprintf(stderr, "kompou init: %s\n", error.c_str());
        return 1;
    }
    auto g = practice::generate(file, answers, lang);
    if (!g.errors.empty()) {
        for (const auto& e : g.errors) fprintf(stderr, "kompou init: %s\n", e.c_str());
        printQuestions(practice::readForm(file));
        fprintf(stderr, "\n%s", kPracticeUsage);
        return 2;
    }
    fs::path dir = dirArg.empty() ? fs::current_path() : fs::u8path(dirArg);
    std::error_code ec;
    fs::create_directories(dir, ec);
    fprintf(stderr, "practice: %s\n", file.c_str());
    // A practice for macOS makes a definition for the macOS targets.
    bool mac = practice::readForm(file).platform == "macos";
    return scaffold(dir, g.installerTs, false, force, buildCommand(mac ? Target::Pkg : Target::Msi));
}

} // namespace kompou::cli
