// `kompou preview`: renders the dialogs of a package (Dialog/Control/... tables) to SVG without
// installing anything. The rendering is an approximation of the Windows controls (fonts and text
// wrapping are estimated), meant for reviewing layouts, texts and conditions, for documentation,
// and for tools that cannot run an installer.
#pragma once

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kompou::msi {

struct PreviewOptions {
    /// Property overrides, e.g. {"Installed", "1"}, {"KompouUIMode", "Remove"}.
    std::map<std::string, std::string> properties;
    /// Dialogs to render (empty = all, in Dialog table order).
    std::vector<std::string> dialogs;
    /// Display scale to lay the dialogs out for (96 = 100%, 120 = 125%, 144 = 150%, 192 = 200%). Fonts
    /// and controls are measured at that DPI; the picture keeps the size of 96 DPI.
    int dpi = 96;
};

struct DialogPreview {
    std::string name;
    std::string svg;
};

/// Throws FatalError when the package cannot be read or has no Dialog table.
std::vector<DialogPreview> renderDialogPreviews(const std::string& msiPath, const PreviewOptions& opt);

/// A layout problem of a dialog (see checkDialogs).
struct DialogIssue {
    std::string code;     // KOMPOU1220..1223
    std::string dialog, control;
    std::string message, fix;
};

/// Static checks of the dialogs of a package, with the text measured as `kompou preview` does:
/// KOMPOU1220 the first control (Control_First) is created hidden, KOMPOU1221 a bitmap created after
/// a control that takes the focus lies on top of it, KOMPOU1222 a text does not fit its control (in
/// the install, change, repair and remove states, at 100%, 125%, 150% and 200% display scale),
/// KOMPOU1223 a transparent text over a bitmap has no colour of its own (unreadable with a contrast theme).
/// Returns nothing for a package without dialogs.
std::vector<DialogIssue> checkDialogs(const std::string& msiPath);

/// The properties the dialog conditions look at for an installer state: install, change, repair,
/// remove or resume. Returns false for an unknown state.
bool previewStateProperties(const std::string& state, std::map<std::string, std::string>& props);

/// A self-contained gallery page that embeds every preview (in the order given).
std::string previewIndexHtml(const std::string& packageName, const std::string& state,
                             const std::vector<DialogPreview>& previews);

/// Writes <name>.svg of every preview and index.html into `dir`, which is created. The package can be of anyone: throws
/// FatalError (KOMPOU7004) before anything is written when the name of a dialog is not one of a file in `dir`, and when a
/// file cannot be written.
void writePreviews(const std::string& dir, const std::string& packageName, const std::string& state,
                   const std::vector<DialogPreview>& previews);

/// Evaluates a Windows Installer condition against `props` (exposed for tests).
bool evaluateCondition(const std::string& condition, const std::map<std::string, std::string>& props);

/// The values that feature and component state terms take in a condition: `&Feature` / `$Component`
/// (the requested action) and `!Feature` / `?Component` (the installed state). INSTALLSTATE values:
/// -1 unknown, 2 absent, 3 local. The defaults describe a first installation.
struct ConditionStates {
    int action = 3;
    int installed = -1;
};
bool evaluateCondition(const std::string& condition, const std::map<std::string, std::string>& props,
                       const ConditionStates& states);

} // namespace kompou::msi
