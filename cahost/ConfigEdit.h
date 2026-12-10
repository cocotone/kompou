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

/// Applies `e` to `file`. When `original` is given it receives what was there before.
/// Removing something that is not there succeeds and changes nothing.
bool applyConfigEdit(const std::wstring& file, const ConfigEdit& e, ConfigOriginal* original, std::string& error);

/// Puts back what `applyConfigEdit` changed: the old value, the removed node, or removes the nodes
/// the edit created. A missing file or node is not an error (it may have been removed meanwhile).
bool restoreConfigEdit(const std::wstring& file, const ConfigEdit& e, const ConfigOriginal& original, std::string& error);

/// For an edit that runs as LocalSystem (a per-machine installation): `file` must be a file on a
/// local fixed drive, with no junction or symbolic link in its path, no other hard link, and only
/// SYSTEM, Administrators or TrustedInstaller as the owners of it and of every folder above it.
/// Otherwise a user could point the edit, or the restore of its backup, at a file of their choice.
/// A missing file passes (its folders are checked). `full` receives the full path to use.
bool checkFileForSystem(const std::wstring& file, std::wstring& full, std::string& error);

} // namespace kompou::cahost
