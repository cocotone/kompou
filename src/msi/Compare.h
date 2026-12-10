// Comparing two packages: `kompou diff old.msi new.msi` and `kompou build --baseline old.msi`.
//
// Besides a table-by-table difference, checkUpgrade() applies the rules that make an
// upgrade from `previous` to `current` work (Windows Installer reference: "Changing the
// Product Code", "Organizing Applications into Components", "Major Upgrades"):
// stable UpgradeCode, increasing ProductVersion, and component GUIDs that keep
// describing the same resources.
#pragma once

#include "core/Diagnostics.h"
#include "msi/Dump.h"

#include <string>

namespace kompou::msi {

struct DiffResult {
    std::string text;   // human-readable difference
    size_t changes = 0; // number of changed summary fields + added/removed/changed rows
};

DiffResult diffSnapshots(const Snapshot& previous, const Snapshot& current);

/// Adds KOMPOU6xxx diagnostics for problems an upgrade from `previous` to `current` would hit.
void checkUpgrade(const Snapshot& previous, const Snapshot& current, Diagnostics& diags);

} // namespace kompou::msi
