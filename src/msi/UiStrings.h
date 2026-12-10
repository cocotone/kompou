// Built-in texts of the installer dialogs (English and Japanese).
//
// Dialog strings are referenced by id from Ui.cpp and can be overridden per package with
// `ui.strings`. UIText rows are the texts Windows Installer itself shows in the feature tree,
// the disk cost list and the progress dialog.
#pragma once

#include <cstddef>

namespace kompou::msi {

struct UiText {
    const char* id;
    const char* en;
    const char* ja;
};

extern const UiText kUiStrings[];
extern const std::size_t kUiStringCount;

extern const UiText kUiTextRows[];  // UIText table
extern const std::size_t kUiTextRowCount;

} // namespace kompou::msi
