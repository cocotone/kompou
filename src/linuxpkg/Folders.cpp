#include "linuxpkg/Folders.h"

namespace kompou::linuxpkg {

const std::vector<LinuxFolder>& linuxFolders() {
    // The Filesystem Hierarchy Standard 3.0, the specifications of freedesktop.org (menu, icons, MIME types), systemd's
    // file-hierarchy(7), and where the hosts look for audio plug-ins (Steinberg's "Plug-in Locations", the CLAP entry.h, LV2).
    static const std::vector<LinuxFolder> folders = {
        {"LinuxOptFolder", "/opt"},
        {"LinuxUsrBinFolder", "/usr/bin"},
        {"LinuxUsrLibFolder", "/usr/lib"},
        {"LinuxUsrShareFolder", "/usr/share"},
        {"LinuxEtcFolder", "/etc"},
        {"LinuxVarLibFolder", "/var/lib"},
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

} // namespace kompou::linuxpkg
