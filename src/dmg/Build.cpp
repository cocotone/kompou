#include "dmg/Build.h"

#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Udif.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::dmg {

std::string fileNameFor(const std::string& productName) {
    std::string name = productName;
    for (auto& c : name)
        if (c == '/' || c == ':') c = '-';
    return name;
}

bool build(const DiskImage& image, const std::string& outPath, const std::string& workDir, Diagnostics& d) {
    std::string backgroundName = image.background.empty() ? std::string() : fs::u8path(image.background).filename().u8string();
    const bool uninstaller = !image.uninstallerPath.empty();
    // The longest name of a package is enough: the uninstaller's is "Uninstall " and the other one.
    const std::pair<std::string, const char*> names[] = {{image.volumeName, "macos.dmg.volumeName"},
                                                         {uninstaller ? image.uninstallerName : image.packageName, "product.name"},
                                                         {backgroundName, "macos.dmg.background"}};
    for (size_t k = 0; k < 3; ++k) {
        auto& [name, where] = names[k];
        if (name.empty() && k < 2) {
            d.error("KOMPOU4106", where, "the name of the volume or of the package on it is empty",
                    "Give product.name (and macos.dmg.volumeName, when it is set) a name.");
            return false;
        }
        if (hfsName(name).size() > kHfsMaxName)
            d.error("KOMPOU4106", where, "'" + name + "' is too long for a name on the disk image",
                    "Names on the volume (Mac OS Extended) have at most 255 UTF-16 code units, counted with accented letters\n"
                    "decomposed. Shorten the name.");
    }
    if (d.hasErrors()) return false;

    // The window: the size of the picture unless it is given.
    int width = image.windowWidth, height = image.windowHeight;
    if ((width <= 0 || height <= 0) && !image.background.empty()) {
        std::ifstream f(fs::u8path(image.background), std::ios::binary);
        std::string head(24, '\0');
        f.read(head.data(), 24);
        auto [w, h] = pngSize(head);
        if (width <= 0) width = w;
        if (height <= 0) height = h;
    }
    if (width <= 0) width = 640;
    if (height <= 0) height = 400;

    HfsVolume volume;
    volume.name = image.volumeName;
    volume.time = image.time;
    volume.items.push_back({image.packageName, false, 0644, image.packagePath, {}, false});
    if (uninstaller) volume.items.push_back({image.uninstallerName, false, 0644, image.uninstallerPath, {}, false});
    std::string backgroundPath;
    if (!image.background.empty()) {
        volume.items.push_back({".background", true, 0755, {}, {}, true});
        backgroundPath = ".background/" + backgroundName;
        volume.items.push_back({backgroundPath, false, 0644, image.background, {}, false});
    }
    volume.items.push_back({".DS_Store", false, 0644, {}, {}, true});

    FinderWindow window;
    window.width = width;
    window.height = height;
    if (image.iconSize > 0) window.iconSize = image.iconSize;
    // The package in the middle, or the package and the uninstaller each in the middle of its half.
    window.icons.push_back({image.packageName, uninstaller ? width / 4 : width / 2, height / 2});
    if (uninstaller) window.icons.push_back({image.uninstallerName, width - width / 4, height / 2});
    try {
        if (!backgroundPath.empty()) {
            auto ids = hfsCatalogIds(volume);
            AliasTarget target;
            target.volumeName = image.volumeName;
            target.volumeCreated = hfsTime(image.time);
            target.path = backgroundPath;
            target.fileId = ids.at(backgroundPath);
            target.parentId = ids.at(".background");
            target.created = hfsTime(image.time);
            window.backgroundAlias = aliasRecord(target);
        }
        volume.items.back().data = dsStore(window);
    } catch (const std::exception& e) {
        d.error("KOMPOU4105", outPath, std::string("could not lay out the volume: ") + e.what(),
                "Check the names of the volume, the package and the picture.");
        return false;
    }

    std::error_code ec;
    fs::create_directories(fs::u8path(workDir), ec);
    if (fs::u8path(outPath).has_parent_path()) fs::create_directories(fs::u8path(outPath).parent_path(), ec);
    std::string raw = (fs::u8path(workDir) / "volume.img").u8string();
    bool ok = writeHfs(volume, raw, d) && writeUdzo(raw, outPath, d);
    fs::remove(fs::u8path(raw), ec);
    return ok;
}

} // namespace kompou::dmg
