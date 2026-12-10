// M1: build a minimal MSI from a definition hard-coded in C++ (no front end).
// Usage: m1_hardcoded <out.msi> <fixtures-dir> [perUser]
#include "msi/Build.h"

#include <cstdio>
#include <cstring>
#include <filesystem>

using namespace kompou;

int main(int argc, char** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: m1_hardcoded <out.msi> <fixtures-dir> [perUser]\n");
        return 2;
    }
    ir::Package pkg;
    pkg.baseDir = argv[2];
    pkg.product.name = "Kompou M1 Sample";
    pkg.product.manufacturer = "Kompou";
    pkg.product.version = "1.0.0";
    pkg.product.upgradeCode = "{0D3F4E92-6D0B-4C5E-9E58-0A1F2B3C4D5E}";
    if (argc > 3 && std::strcmp(argv[3], "perUser") == 0) pkg.product.scope = ir::InstallScope::PerUser;

    pkg.directories.push_back({"INSTALLFOLDER", "ProgramFiles64Folder", "Kompou M1 Sample", "", "directories.INSTALLFOLDER"});
    ir::Feature f;
    f.id = "Main";
    f.title = "Main";
    f.where = "features.Main";
    pkg.features.push_back(f);

    ir::Component c;
    c.id = "HelloTxt";
    c.directory = "INSTALLFOLDER";
    c.features = {"Main"};
    c.where = "components.HelloTxt";
    ir::File file;
    file.source = (std::filesystem::u8path(argv[2]) / "hello.txt").u8string();
    file.where = "components.HelloTxt.files[0]";
    c.files.push_back(file);
    pkg.components.push_back(c);

    msi::BuildOptions opt;
    opt.outputPath = argv[1];
    opt.dumpTablesPath = std::string(argv[1]) + ".tables.json";
    Diagnostics diags;
    bool ok = msi::buildMsi(pkg, opt, diags);
    printDiagnostics(diags, false);
    std::printf("%s: %s\n", ok ? "built" : "FAILED", argv[1]);
    return ok ? 0 : 1;
}
