// Installer dialogs: `ui: { dialogs: "simple" | "folder" | "features" | "setupType" | "scope" }`.
//
// Generates the Dialog, Control, ControlEvent, ControlCondition, EventMapping, TextStyle,
// UIText, RadioButton, CheckBox, ComboBox and Binary (bitmaps) rows plus the InstallUISequence /
// AdminUISequence entries of a complete wizard: welcome, license, scope, destination folder,
// feature tree, setup type, ready, progress, finish, maintenance (change/repair/remove),
// files in use, disk space, cancel and error dialogs, and the pages of ui.pages. See docs/ui.md.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"
#include "msi/Tables.h"

#include <functional>
#include <string>
#include <vector>

namespace kompou::msi {

struct UiContext {
    const ir::Package& pkg;
    Database& db;
    Diagnostics& diags;
    std::string workDir;                                                  // for the generated bitmaps
    std::function<void(const std::string&, const std::string&)> setProperty;
    std::function<std::string(const std::string&)> property;               // "" when not set
    std::vector<std::string>& secureProperties;
    std::vector<std::string>& hiddenProperties;                           // MsiHiddenProperties
    std::vector<ir::SequenceEntry>& sequenceEntries;
    std::function<std::string(const std::string&)> fileName;              // File key -> long file name ("" = unknown)
};

/// Adds the dialog tables when `pkg.ui.dialogs` is set. Reports KOMPOU12xx diagnostics.
void addUi(UiContext& ctx);

/// Ids accepted by `ui.strings` (for docs and error messages).
std::vector<std::string> uiStringIds();

/// Writes the default banner (493x58) and dialog (493x312) bitmaps. Exposed for tests/docs.
void writeDefaultBannerBitmap(const std::string& path);
void writeDefaultDialogBitmap(const std::string& path);

} // namespace kompou::msi
