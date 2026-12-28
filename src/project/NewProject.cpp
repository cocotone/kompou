#include "project/NewProject.h"

#include "core/Text.h"
#include "core/Uuid.h"
#include "practice/Generate.h"

#include <filesystem>
#include <fstream>
#include <set>
#include <stdexcept>

extern const unsigned char kompou_types_dts[];
extern const unsigned long long kompou_types_dts_size;

namespace fs = std::filesystem;

namespace kompou::project {

using pipeline::Target;

namespace {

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
    INSTALLFOLDER: { parent: @PARENT@, name: @FOLDER@ },
  },
  features: {
    Main: { title: "My App" },
  },
  components: {
    Readme: { directory: "INSTALLFOLDER", feature: "Main", file: "README.txt" },
  },
@MACOS@@LINUX@});
)";

const char* kBuildAll = R"(// Windows:  kompou build --validate      installer.msi, checked with the ICE rules (--validate works on Windows only)
// macOS:    kompou build --target pkg    installer.pkg and its uninstaller; --target dmg: a disk image with both
@LINUX_BUILD@const mac = target() === "pkg" || target() === "dmg";
@LINUX_CONST@
)";

// Only in the definition of a kompou that has the experimental Linux targets.
const char* kBuildAllLinux =
    "// Linux:    kompou build --target deb    installer.deb for Debian and Ubuntu; --target rpm: for Fedora, RHEL and openSUSE (experimental)\n";
const char* kLinuxConst = "const linux = target() === \"deb\" || target() === \"rpm\";\n";

const char* kBuildMsi = R"(// Build:    kompou build installer.ts --dump-tables --validate    (--validate works on Windows only)
// Install:  msiexec /i installer.msi /l*v install.log
)";

const char* kBuildPkg = R"(// Build:    kompou build installer.ts --target pkg
// Install:  sudo installer -pkg installer.pkg -target /
)";

const char* kBuildDmg = R"(// Build:    kompou build installer.ts --target dmg
// Install:  open installer.dmg, then the package in it
)";

const char* kBuildDeb = R"(// Build:    kompou build installer.ts --target deb
// Install:  sudo apt install ./installer.deb
)";

const char* kBuildRpm = R"(// Build:    kompou build installer.ts --target rpm
// Install:  sudo dnf install ./installer.rpm
)";

const char* kMacosSection = R"(  macos: {
    // Your own reverse-DNS name. Never change it after a release: macOS keeps the receipts under it.
    pkg: { identifier: "com.example.my-app" },
  },
)";

const char* kLinuxSection = R"(  linux: {
    packageName: "my-app", // never change it after a release: apt and dnf know the product by it
    maintainer: "My Company <support@example.com>",
@RPM@  },
)";

const char* kRpmSection = R"(    rpm: { license: "LicenseRef-Proprietary" }, // an SPDX expression, e.g. "MIT"
)";

} // namespace

std::string exampleInstaller(std::optional<Target> target) {
    const bool msi = !target || *target == Target::Msi, mac = !target || pipeline::isMacos(*target);
    const bool linux_ = target ? pipeline::isLinux(*target) : pipeline::kLinuxTargets;
    std::string s = replaceAll(kInstallerTemplate, "@IMPORTS@", target ? "defineProduct" : "defineProduct, target");
    s = replaceAll(s, "@HOW_TO_BUILD@", !target                  ? kBuildAll
                                        : *target == Target::Msi ? kBuildMsi
                                        : *target == Target::Pkg ? kBuildPkg
                                        : *target == Target::Dmg ? kBuildDmg
                                        : *target == Target::Deb ? kBuildDeb
                                                                 : kBuildRpm);
    s = replaceAll(s, "@LINUX_BUILD@", linux_ ? kBuildAllLinux : "");
    s = replaceAll(s, "@LINUX_CONST@", linux_ ? kLinuxConst : "");
    s = replaceAll(s, "@UPGRADE_CODE@", formatGuid(uuidV4()));
    s = replaceAll(s, "@UPGRADE_CODE_NOTE@", msi ? "keep this GUID forever: it ties versions together"
                                                 : "a .msi of the product uses it; the other packages do not");
    s = replaceAll(s, "@PARENT@", !target  ? std::string(linux_ ? "linux ? \"LinuxOptFolder\" : " : "") + "mac ? \"MacApplicationSupportFolder\" : \"ProgramFiles64Folder\""
                                  : msi    ? "\"ProgramFiles64Folder\""
                                  : linux_ ? "\"LinuxOptFolder\""
                                           : "\"MacApplicationSupportFolder\"");
    s = replaceAll(s, "@FOLDER@", !target && linux_ ? "linux ? \"my-app\" : \"My App\"" : linux_ ? "\"my-app\"" : "\"My App\"");
    s = replaceAll(s, "@MACOS@", mac ? kMacosSection : "");
    s = replaceAll(s, "@LINUX@", linux_ ? kLinuxSection : "");
    return replaceAll(s, "@RPM@", !target || *target == Target::Rpm ? kRpmSection : "");
}

const char* const kExampleReadme = "Installed by Kompou.\r\n";

Target hostTarget() {
#if defined(__APPLE__)
    if (pipeline::kMacosTargets) return Target::Pkg;
#endif
    return Target::Msi;
}

namespace {

/// What is wrong with the name of a project's folder, or empty.
std::string nameError(const std::string& name) {
    if (name.empty()) return "enter the project name";
    for (unsigned char c : name)
        if (c < 0x20 || c == 0x7F || std::string("<>:\"/\\|?*").find(char(c)) != std::string::npos)
            return "the project name is the name of a folder: it cannot have any of < > : \" / \\ | ? *";
    // "." and ".." too. Windows drops these at the end of a name.
    if (name.back() == '.' || name.back() == ' ') return "the project name cannot end with a dot or a space";
    static const std::set<std::string> devices = {"con",  "prn",  "aux",  "nul",  "com1", "com2", "com3", "com4",
                                                  "com5", "com6", "com7", "com8", "com9", "lpt1", "lpt2", "lpt3",
                                                  "lpt4", "lpt5", "lpt6", "lpt7", "lpt8", "lpt9"};
    if (devices.count(toLowerAscii(name.substr(0, name.find('.'))))) return "Windows does not allow a folder with the name " + name;
    return {};
}

void writeFile(const fs::path& path, const std::string& content) {
    std::ofstream f(path, std::ios::binary);
    f << content;
    f.close();
    if (!f) throw std::runtime_error("cannot write " + path.u8string());
}

} // namespace

Created createProject(const std::string& location, const std::string& name, const std::string& installerTs, const char* readme) {
    Created r;
    if (auto e = nameError(name); !e.empty()) r.errors.push_back(e);
    if (location.empty()) r.errors.push_back("choose the location of the project");
    // The current folder of a desktop app is no place that the user chose.
    else if (!fs::u8path(location).is_absolute()) r.errors.push_back("give the whole path of the location, not " + location);
    if (!r.errors.empty()) return r;
    try {
        fs::path dir = fs::u8path(location) / fs::u8path(name);
        if (fs::exists(dir) && !(fs::is_directory(dir) && fs::is_empty(dir))) {
            r.errors.push_back(dir.u8string() + " is there already: enter another name, or choose another location");
            return r;
        }
        fs::create_directories(dir);
        writeFile(dir / "msi.d.ts", std::string(reinterpret_cast<const char*>(kompou_types_dts), size_t(kompou_types_dts_size)));
        writeFile(dir / "tsconfig.json", practice::kProjectTsconfig);
        if (readme) writeFile(dir / "README.txt", readme);
        writeFile(dir / "installer.ts", installerTs);
        r.installer = (dir / "installer.ts").u8string();
    } catch (const std::exception& e) {
        r.errors.push_back("cannot make the project " + name + " in " + location + ": " + e.what());
    }
    return r;
}

} // namespace kompou::project
