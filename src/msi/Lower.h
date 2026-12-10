// The "middle" layer: applies Windows Installer semantics to the IR and produces
// concrete tables.
//
//  * deterministic component GUIDs (UUID v5 of the key path location)
//  * component rules (exactly one KeyPath per component, 64-bit attribute,
//    CreateFolder for directory key paths (ICE18), RemoveFile for per-user
//    folders (ICE64))
//  * 8.3 short names (Filename / DefaultDir data types)
//  * standard action sequence numbers
//  * Upgrade table + FindRelatedProducts/RemoveExistingProducts for major upgrades
//  * JavaScript custom actions (Binary + CustomAction + KompouScript rows)
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "msi/Cabinet.h"
#include "msi/Tables.h"

#include <string>
#include <vector>

namespace kompou::msi {

struct LowerOptions {
    std::string workDir;    // scratch directory for generated files (cab, scripts)
    std::string caHostDll;  // CA host DLL matching the package platform (only needed with JS custom actions)
};

/// One cabinet of the package (Media table row).
struct CabinetPlan {
    std::string name;               // file or stream name (without '#')
    std::vector<CabEntry> entries;  // in File.Sequence order
};

/// A file of an uncompressed layout: copied to `relativePath` below the .msi's folder.
struct LayoutFile {
    std::string sourcePath;
    std::string relativePath;
};

struct LowerResult {
    Database db;
    std::vector<CabEntry> cabEntries;  // every file, in File.Sequence order
    std::vector<CabinetPlan> cabinets;  // layout embedded or external
    bool embedCabinets = true;          // false: the cabinets are files next to the .msi
    std::vector<LayoutFile> layoutFiles;  // layout uncompressed
};

/// Returns false (with diagnostics) if the definition is invalid.
bool lower(const ir::Package& pkg, const LowerOptions& opt, LowerResult& out, Diagnostics& diags);

/// Standard directory properties that Windows Installer resolves itself
/// (reference: "System Folder Properties"). Used by validation and the d.ts.
bool isStandardDirectory(const std::string& id);

/// Of a standard directory: whether it is in the user profile, and whether it is a 32-bit location
/// on 64-bit Windows. False if `id` is not a standard directory.
bool standardDirectoryFlags(const std::string& id, bool& profile, bool& bits32);

/// An id cut to the 72 characters of an Identifier, as Kompou does for generated ids.
std::string limitIdentifier(const std::string& id);

} // namespace kompou::msi
