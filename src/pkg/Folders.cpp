#include "pkg/Folders.h"

namespace kompou::pkg {

const std::vector<MacFolder>& macFolders() {
    // Audio plug-in folders: where the hosts look for each format (Apple's Audio Unit documentation,
    // Steinberg's VST 3 "Plugin Locations", the CLAP entry.h, the AAX SDK).
    static const std::vector<MacFolder> folders = {
        {"MacApplicationsFolder", "/Applications"},
        {"MacUtilitiesFolder", "/Applications/Utilities"},
        {"MacLibraryFolder", "/Library"},
        {"MacApplicationSupportFolder", "/Library/Application Support"},
        {"MacAudioPlugInsFolder", "/Library/Audio/Plug-Ins"},
        {"MacComponentsFolder", "/Library/Audio/Plug-Ins/Components"},
        {"MacVST3Folder", "/Library/Audio/Plug-Ins/VST3"},
        {"MacVSTFolder", "/Library/Audio/Plug-Ins/VST"},
        {"MacCLAPFolder", "/Library/Audio/Plug-Ins/CLAP"},
        {"MacAAXFolder", "/Library/Application Support/Avid/Audio/Plug-Ins"},
        {"MacAudioPresetsFolder", "/Library/Audio/Presets"},
        {"MacFontsFolder", "/Library/Fonts"},
        {"MacFrameworksFolder", "/Library/Frameworks"},
        {"MacPreferencesFolder", "/Library/Preferences"},
        {"MacLaunchAgentsFolder", "/Library/LaunchAgents"},
        {"MacLaunchDaemonsFolder", "/Library/LaunchDaemons", true},
        {"MacUsrLocalBinFolder", "/usr/local/bin", true},
    };
    return folders;
}

const MacFolder* findMacFolder(const std::string& id) {
    for (auto& f : macFolders())
        if (id == f.id) return &f;
    return nullptr;
}

} // namespace kompou::pkg
