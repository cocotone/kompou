#include "ir/WindowsOnly.h"

#include <tuple>

namespace kompou::ir {

std::vector<WindowsOnly> windowsOnly(const Feature& f) {
    if (f.conditions.empty()) return {};
    return {{f.where + ".conditions", "conditions", "Windows Installer conditions"}};
}

std::vector<WindowsOnly> windowsOnly(const Component& c) {
    std::vector<WindowsOnly> out;
    for (auto& file : c.files) {
        if (!file.permissions.empty()) out.push_back({file.where + ".permissions", "permissions", "Windows permissions, SDDL"});
        if (file.font) out.push_back({file.where + ".font", "font", "registering a font with Windows"});
    }
    if (!c.condition.empty()) out.push_back({c.where + ".condition", "condition", "a Windows Installer condition"});
    const std::tuple<bool, const char*, const char*> lists[] = {
        {!c.registry.empty(), "registry", "registry values"},
        {!c.removeRegistry.empty(), "removeRegistry", "removing registry values"},
        {!c.shortcuts.empty(), "shortcuts", "Start menu and desktop shortcuts"},
        {!c.removeFiles.empty(), "removeFiles", "files Windows Installer removes"},
        {!c.environment.empty(), "environment", "environment variables of Windows"},
        {!c.services.empty(), "services", "Windows services"},
        {!c.iniFiles.empty(), "iniFiles", ".ini file entries"},
        {!c.extensions.empty(), "extensions", "file types registered with Windows"},
        {!c.classes.empty(), "classes", "COM classes"},
        {!c.typeLibs.empty(), "typeLibs", "COM type libraries"},
        {!c.moveFiles.empty(), "moveFiles", "files Windows Installer copies or moves"},
    };
    for (auto& [present, key, what] : lists)
        if (present) out.push_back({c.where + "." + key, key, what});
    for (auto& cf : c.createFolders)
        if (!cf.permissions.empty()) out.push_back({cf.where + ".permissions", "permissions", "Windows permissions, SDDL"});
    return out;
}

std::vector<WindowsOnly> windowsOnly(const Package& p) {
    std::vector<WindowsOnly> out;
    for (auto& e : p.native) {
        if (e.kind == "firewall") out.push_back({e.where, "firewall", "a rule of the Windows firewall"});
        else if (e.kind == "configEdit") out.push_back({e.where, "configEdits", "configuration edits run by Windows Installer"});
        else if (e.kind == "scheduledTask") out.push_back({e.where, "scheduledTasks", "tasks of the Windows Task Scheduler"});
        else out.push_back({e.where, "closeApplications", "programs Windows Installer closes"});
    }
    if (!p.customActions.empty()) out.push_back({p.customActions.front().where, "customActions", "custom actions run by Windows Installer"});
    if (!p.searches.empty()) out.push_back({p.searches.front().where, "searches", "registry and file searches of Windows Installer"});
    if (!p.launchConditions.empty()) out.push_back({p.launchConditions.front().where, "launchConditions", "Windows Installer conditions"});
    if (!p.msi.tables.empty()) out.push_back({p.msi.tables.front().where, "tables", "rows of Windows Installer tables"});
    if (!p.msi.sequenceEntries.empty()) out.push_back({p.msi.sequenceEntries.front().where, "sequences", "Windows Installer sequences"});
    if (!p.msi.binaries.empty()) out.push_back({"definition.binaries", "binaries", "the Binary table of Windows Installer"});
    if (!p.ui.pages.empty()) out.push_back({p.ui.pages.front().where, "ui.pages", "pages of the Windows Installer dialogs"});
    return out;
}

} // namespace kompou::ir
