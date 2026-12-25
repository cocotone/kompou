// Kompou custom action host (0BSD, see cahost/LICENSE): edits of XML and JSON configuration
// files (component `configEdits`). No Windows Installer calls here: the native actions
// (Native.cpp) decide when an edit is applied, rolled back or undone, and tests call these
// functions directly.
#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kompou::cahost {

struct ConfigEdit {
    std::string format;              // xml | json
    std::string path;                // XPath (xml) or JSON pointer (json)
    std::string action = "set";      // set | remove
    std::string value;               // set: the text (xml) or the value (json, see `type`)
    std::string type = "string";     // json: string | number | boolean | json
    std::vector<std::pair<std::string, std::string>> namespaces;  // xml: prefix -> URI for the XPath
};

/// What an edit replaced, so that it can be put back on uninstall.
struct ConfigOriginal {
    bool existed = false;   // the node / member was there before the edit
    std::string value;      // set: its text (xml) or JSON text; remove: its outer XML or JSON text
    std::string parent;     // remove: path of the parent (to insert it again)
    std::string key;        // remove (json): the member name or array index
    std::string after;      // remove (json object member): the member before it ("" = it was the first)
    std::string created;    // set: path of the outermost node the edit created ("" = none)

    std::string toJson() const;
    static bool fromJson(const std::string& json, ConfigOriginal& out);
};

/// A configuration file that stays open from its check to the end of the edit. Its backup, the edit and a restore all go
/// through the one handle, and nobody else can write, rename or delete the file meanwhile: what was checked is what is
/// edited, whatever happens to the folders and names on its path.
class ConfigFile {
public:
    ConfigFile() = default;
    ConfigFile(const ConfigFile&) = delete;
    ConfigFile& operator=(const ConfigFile&) = delete;
    ~ConfigFile();

    /// Opens `file`; `asSystem` for an edit that runs as LocalSystem: checkFileForSystem first, then the same checks on
    /// the open file. False when they refuse it. A file that is missing or cannot be opened is no refusal: missing()
    /// tells the first, and read() and write() fail with the reason.
    bool open(const std::wstring& file, bool asSystem, std::string& error);

    bool missing() const;
    bool read(std::string& out, std::string& error) const;
    bool write(const std::string& text, std::string& error);

private:
    void* handle_ = nullptr;
    bool writable_ = false;
    unsigned long openError_ = 0;  // why there is no handle, or no right to write
};

/// Applies `e` to `file`. When `original` is given it receives what was there before.
/// Removing something that is not there succeeds and changes nothing.
bool applyConfigEdit(ConfigFile& file, const ConfigEdit& e, ConfigOriginal* original, std::string& error);
bool applyConfigEdit(const std::wstring& file, const ConfigEdit& e, ConfigOriginal* original, std::string& error);

/// Puts back what `applyConfigEdit` changed: the old value, the removed node, or removes the nodes
/// the edit created. A missing file or node is not an error (it may have been removed meanwhile).
bool restoreConfigEdit(ConfigFile& file, const ConfigEdit& e, const ConfigOriginal& original, std::string& error);
bool restoreConfigEdit(const std::wstring& file, const ConfigEdit& e, const ConfigOriginal& original, std::string& error);

/// For an edit that runs as LocalSystem (a per-machine installation): `file` must be a file on a
/// local fixed drive, with no junction or symbolic link in its path, no other hard link, and only
/// SYSTEM, Administrators or TrustedInstaller as the owners of it and of every folder above it.
/// Otherwise a user could point the edit, or the restore of its backup, at a file of their choice.
/// A missing file passes (its folders are checked). `full` receives the full path to use.
/// The path can change after this: ConfigFile::open repeats the checks on the open file (checkOpenFile).
bool checkFileForSystem(const std::wstring& file, std::wstring& full, std::string& error);

/// The checks of checkFileForSystem on an open file (a HANDLE): it is the file at `full`, and not one that a link put on
/// the path meanwhile leads to, it has no other name, and it belongs to the administrators.
bool checkOpenFile(void* handle, const std::wstring& full, std::string& error);

/// Whether the owner in the security descriptor `sddl` ("O:SYG:SY...") is SYSTEM, Administrators or TrustedInstaller.
/// Otherwise (also without a readable owner) `who` names it.
bool ownedByAdministrators(const std::wstring& sddl, std::string& who);

} // namespace kompou::cahost
