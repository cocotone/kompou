// `kompou init [dir]`: scaffolds installer.ts, msi.d.ts, tsconfig.json, README.txt and package.json.
#include "cli/Commands.h"

#include "core/Text.h"
#include "core/Uuid.h"
#include "frontend/Frontend.h"

#include <filesystem>
#include <fstream>

extern const unsigned char kompou_types_dts[];
extern const unsigned long long kompou_types_dts_size;

namespace fs = std::filesystem;

namespace kompou::cli {

namespace {

const char* kInstallerTemplate = R"(import { defineProduct } from "kompou";

// Build:    kompou build installer.ts --dump-tables --validate
// Install:  msiexec /i installer.msi /l*v install.log
export default defineProduct({
  product: {
    name: "My App",
    manufacturer: "My Company",
    version: "1.0.0",
    upgradeCode: "@UPGRADE_CODE@", // keep this GUID forever: it ties versions together
  },
  directories: {
    INSTALLFOLDER: { parent: "ProgramFiles64Folder", name: "My App" },
  },
  features: {
    Main: { title: "My App" },
  },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "README.txt" },
  },
});
)";

const char* kTsconfig = R"({
  "compilerOptions": {
    "target": "ES2020",
    "module": "ESNext",
    "moduleResolution": "Bundler",
    "strict": true,
    "noEmit": true,
    "skipLibCheck": false
  },
  "include": ["installer.ts", "msi.d.ts", "**/*.ts"]
}
)";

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

} // namespace

int cmdInit(const ParsedArgs& a) {
    fs::path dir = a.positional.empty() ? fs::current_path() : fs::u8path(a.positional[0]);
    std::error_code ec;
    fs::create_directories(dir, ec);
    bool force = a.has("--force");
    std::string dts(reinterpret_cast<const char*>(kompou_types_dts), size_t(kompou_types_dts_size));
    if (a.has("--types-only")) {
        writeIfMissing(dir / "msi.d.ts", dts, true);
        return 0;
    }
    writeIfMissing(dir / "installer.ts", replaceAll(kInstallerTemplate, "@UPGRADE_CODE@", formatGuid(uuidV4())), force);
    writeIfMissing(dir / "msi.d.ts", dts, true);  // always refresh the types
    writeIfMissing(dir / "tsconfig.json", kTsconfig, force);
    writeIfMissing(dir / "README.txt", "Installed by Kompou.\r\n", force);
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
        fprintf(stderr, "\nesbuild: %s\nnext: kompou build --validate\n", esbuild.c_str());
        fprintf(stderr, "optional, with Node.js: %s (pins esbuild in the project, adds npm run typecheck)\n",
                npmStep.c_str());
    } else {
        fprintf(stderr,
                "\nesbuild was not found. Put esbuild.exe next to kompou.exe (the release zip has it), or with Node.js:\n"
                "next: %s && kompou build --validate\n",
                npmStep.c_str());
    }
    return 0;
}

} // namespace kompou::cli
