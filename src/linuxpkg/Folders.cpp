#include "linuxpkg/Folders.h"

namespace kompou::linuxpkg {

const std::vector<LinuxFolder>& linuxFolders() {
    // The Filesystem Hierarchy Standard 3.0, the specifications of freedesktop.org (menu, icons, MIME types), systemd's
    // file-hierarchy(7), and where the hosts look for audio plug-ins (Steinberg's "Plug-in Locations", the CLAP entry.h, LV2).
    static const std::vector<LinuxFolder> folders = {
        {"LinuxOptFolder", "/opt"},
        {"LinuxUsrBinFolder", "/usr/bin"},
        {"LinuxUsrSbinFolder", "/usr/sbin"},
        {"LinuxUsrLibFolder", "/usr/lib"},
        {"LinuxLibraryFolder", "/usr/lib64"},
        {"LinuxUsrLibexecFolder", "/usr/libexec"},
        {"LinuxUsrShareFolder", "/usr/share"},
        {"LinuxUsrLocalFolder", "/usr/local"},
        {"LinuxEtcFolder", "/etc"},
        {"LinuxVarLibFolder", "/var/lib"},
        {"LinuxVarLogFolder", "/var/log"},
        {"LinuxVarCacheFolder", "/var/cache"},
        {"LinuxApplicationsFolder", "/usr/share/applications"},
        {"LinuxIconsFolder", "/usr/share/icons/hicolor"},
        {"LinuxMimePackagesFolder", "/usr/share/mime/packages"},
        {"LinuxFontsFolder", "/usr/share/fonts"},
        {"LinuxSystemdSystemFolder", kSystemUnitFolder},
        {"LinuxVST3Folder", "/usr/lib/vst3"},
        {"LinuxCLAPFolder", "/usr/lib/clap"},
        {"LinuxLV2Folder", "/usr/lib/lv2"},
    };
    return folders;
}

const LinuxFolder* findLinuxFolder(const std::string& id) {
    for (auto& f : linuxFolders())
        if (id == f.id) return &f;
    return nullptr;
}

std::string folderPath(const LinuxFolder& folder, const std::string& target, ir::Platform platform) {
    const std::string id = folder.id;
    if (id == "LinuxLibraryFolder") {
        if (target == "deb") return platform == ir::Platform::X86 ? "/usr/lib/i386-linux-gnu" : platform == ir::Platform::Arm64 ? "/usr/lib/aarch64-linux-gnu" : "/usr/lib/x86_64-linux-gnu";
        if (platform == ir::Platform::X86) return "/usr/lib";
    }
    if (target == "rpm" && platform != ir::Platform::X86 && id == "LinuxLV2Folder") return "/usr/lib64/lv2";
    return folder.path;
}

} // namespace kompou::linuxpkg
