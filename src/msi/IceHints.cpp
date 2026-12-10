// Explanations for ICE messages: what the rule protects and how to fix it in an
// Kompou definition. Rule descriptions follow the "ICE Reference" section of the
// Windows Installer documentation.
#include "msi/Validate.h"

#include <map>

namespace kompou::msi {

std::string iceHint(const std::string& ice) {
    static const std::map<std::string, std::string> hints = {
        {"ICE02", "Why: A component's KeyPath must point at a File/Registry row that belongs to the same component.\n"
                  "How: set `keyPath: true` on a file or registry value of that component."},
        {"ICE03", "Why: A value does not match its column's data type (identifier, GUID, formatted text, ...).\n"
                  "How: check the row named in `at`; ids must be letters/digits/_/. and start with a letter or _."},
        {"ICE06", "Why: A column described in _Validation is missing from the table.\n"
                  "How: if this comes from a custom table, declare every column in table(name, { columns })."},
        {"ICE08", "Why: Two components share the same ComponentId GUID.\n"
                  "How: remove explicit `guid`s that were copied, or let Kompou derive them."},
        {"ICE09", "Why: Components installed into SystemFolder should be permanent.\n"
                  "How: add `permanent: true` to the component, or install somewhere else."},
        {"ICE18", "Why: A component without a KeyPath uses its directory as key path, so the directory must be in CreateFolder.\n"
                  "How: add `createFolders: [\"<DirectoryId>\"]` or give the component a file/registry key path."},
        {"ICE21", "Why: Every component must belong to at least one feature.\n"
                  "How: add `feature: \"<FeatureId>\"` to the component."},
        {"ICE27", "Why: An action is scheduled in the wrong place or order in a sequence table.\n"
                  "How: move the custom action (e.g. deferred actions between InstallInitialize and InstallFinalize)."},
        {"ICE30", "Why: Two components install a file with the same name into the same directory.\n"
                  "How: keep each target path in exactly one component."},
        {"ICE33", "Why: Registry rows under HKCR describe COM/file associations that should use Class/ProgId/Extension tables.\n"
                  "This is a warning; it is safe to keep the Registry rows if you do not need advertising."},
        {"ICE38", "Why: A component installed into the user profile must use a HKCU registry value as key path.\n"
                  "How: add registry: [{ root: \"HKCU\", key: \"Software\\\\<Mfr>\\\\<Product>\", name: \"<id>\", type: \"integer\", value: 1, keyPath: true }]."},
        {"ICE43", "Why: A component with non-advertised shortcuts must use a HKCU registry value as key path.\n"
                  "How: put the shortcut in its own component in the shortcut's folder with a HKCU key path\n"
                  "(the `startMenuShortcut()` helper does this)."},
        {"ICE57", "Why: A component mixes per-user and per-machine data (e.g. HKCU value with a per-machine file key path).\n"
                  "How: split per-user resources (HKCU, profile folders) into their own component with a HKCU key path."},
        {"ICE61", "Why: Upgrade table problem. When `allowSameVersionUpgrades` is true, ICE61 warns that VersionMax\n"
                  "includes the current version; this is intentional and can be ignored."},
        {"ICE64", "Why: A directory created in the user profile is not removed on uninstall.\n"
                  "How: add removeFiles: [{ directory: \"<DirId>\", on: \"uninstall\" }] to a component in that folder\n"
                  "(Kompou adds it automatically when a component installs into or puts a shortcut into the folder)."},
        {"ICE69", "Why: A formatted string references a file ([#File]) that belongs to a different component.\n"
                  "How: use `target: { file: \"<FileId>\" }` (Kompou then emits a [DIR]name path), or move the reference."},
        {"ICE80", "Why: A 64-bit component is installed into a 32-bit folder (or vice versa).\n"
                  "How: use ProgramFiles64Folder for x64 packages, or set `win64: false` on the component."},
        {"ICE82", "Why: Two actions share the same sequence number.\n"
                  "How: use `after`/`before` instead of explicit sequence numbers."},
        {"ICE90", "Why: A shortcut's directory is a public property; the shortcut may end up in an unexpected location.\n"
                  "How: give shortcut folders mixed-case ids (e.g. AppMenuFolder instead of APPMENU)."},
        {"ICE91", "Why: A file is installed into a per-user folder in a per-machine package; it is only installed for the\n"
                  "installing user. How: use a per-machine folder (CommonAppDataFolder) or a per-user package."},
        {"ICE99", "Why: A directory id equals a Windows Installer property name.\n"
                  "How: rename the directory id."},
        {"ICE105", "Why: Per-user packages must not write to per-machine locations.\n"
                   "How: install to LocalAppDataFolder/ProgramFiles64Folder (redirected for per-user) and use HKCU."},
    };
    auto it = hints.find(ice);
    return it == hints.end() ? std::string{} : it->second;
}

} // namespace kompou::msi
