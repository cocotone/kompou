#include "linuxpkg/Folders.h"

#include <algorithm>
#include <set>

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

bool isSystemFolder(const std::string& path, const std::string& target) {
    // Those of LinuxFolder with those above them, the sizes and kinds of icons, manual pages, and others that a link can be in.
    static const std::set<std::string> shared = [] {
        std::set<std::string> out = {"/usr/lib64/lv2", "/usr/lib64/cmake", "/usr/lib64/pkgconfig", "/usr/include",
                                     "/usr/local/bin", "/usr/local/etc", "/usr/local/games", "/usr/local/include", "/usr/local/lib", "/usr/local/lib64", "/usr/local/libexec", "/usr/local/sbin",
                                     "/usr/local/share", "/usr/local/share/applications", "/usr/local/share/info", "/usr/local/share/man", "/usr/local/src",
                                     "/usr/share/doc", "/usr/share/man", "/usr/share/licenses", "/usr/share/metainfo", "/usr/share/pixmaps",
                                     "/usr/lib/udev", "/usr/lib/udev/rules.d", "/usr/lib/systemd/user",
                                     "/etc/xdg", "/etc/xdg/autostart", "/etc/udev", "/etc/udev/rules.d", "/etc/systemd", "/etc/systemd/system"};
        for (auto& f : linuxFolders())
            for (std::string p = f.path; !p.empty(); p.resize(p.rfind('/'))) out.insert(p);
        return out;
    }();
    static const std::string icons = std::string(findLinuxFolder("LinuxIconsFolder")->path) + "/";
    auto below = [&](const std::string& folder) { return path.rfind(folder, 0) == 0; };
    if (target == "deb" && (path == "/usr/lib/x86_64-linux-gnu" || path == "/usr/lib/aarch64-linux-gnu" || path == "/usr/lib/i386-linux-gnu")) return true;
    return shared.count(path) || (below(icons) && std::count(path.begin() + std::ptrdiff_t(icons.size()), path.end(), '/') <= 1) || below("/usr/share/man/") ||
           below("/usr/local/share/man/");
}

} // namespace kompou::linuxpkg
