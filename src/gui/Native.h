// Win32 helpers for kompou-gui that choc does not provide: file dialogs and shell integration.
#pragma once

#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kompou::gui {

enum class FileDialogKind {
    Definition,  // installer.ts / .js / .json
    Package,     // .msi
    AnyFile,     // anything (e.g. an esbuild executable)
    Practice,    // a practice (.json)
    Folder,      // a folder (e.g. a folder of practices)
};

/// Shows the standard Open dialog in `initialDir` (a folder that exists, or empty for the system's choice). Its
/// filter shows only the files of `kind`; for Folder it chooses a folder. `places` are folders the user worked in lately (that exist): they are added
/// to the dialog's navigation pane where the platform lets an app do that. Returns the chosen path (UTF-8), or
/// nothing if cancelled.
std::optional<std::string> showOpenDialog(void* owner, FileDialogKind kind, const std::string& initialDir,
                                          const std::vector<std::string>& places);

/// Opens a URL or a document with its default program.
void shellOpen(const std::string& target);

/// Shows a file in Explorer, selected.
void revealInExplorer(const std::string& path);

/// Opens a file at a line in an external editor: VS Code (`code -g`) when it is on PATH, otherwise
/// the file's default "edit" verb, otherwise Notepad.
void openInEditor(const std::string& path, int line);

/// Last write time of a file in milliseconds since the Unix epoch, or -1 if it does not exist.
long long fileTimeMs(const std::string& path);

/// Gives a window the application icon (resource 1, src/res/kompou.ico) for its title bar, Alt+Tab
/// and the taskbar, at the sizes for the DPI of the window's monitor. choc registers its window
/// class with only the small system icon.
void setWindowIcon(void* window);

/// Whether Windows is set to dark mode for apps (Settings > Personalization > Colors).
bool systemUsesDarkTheme();

/// Matches the title bar to the page: dark or light caption buttons and text, and on Windows 11 a
/// caption colour equal to the page's base layer, so that the title bar and the page's title area
/// read as one surface (as with Mica). `chosen`: the user chose the theme in the app; false: it is the system's, and the
/// window follows the system (macOS and Linux, where the page gets the window's theme as prefers-color-scheme).
void setWindowTheme(void* window, bool dark, bool chosen);

/// Asks in a dialog of the OS, modal to the window, whether to discard the unsaved changes. True when the user agrees.
/// False without a dialog while another of these questions is open. On the message thread.
bool confirmDiscard(void* window, const std::string& question);

/// Asks with confirmDiscard before the window is closed, or the app quit (macOS), while `unsaved()` is true; it stays open
/// when the user does not agree. `unsaved()` runs on the message thread. For the app's one window.
void askBeforeClosing(void* window, std::function<bool()> unsaved);

/// The question of askBeforeClosing.
inline constexpr char closeQuestion[] = "There are unsaved changes. Close Kompou and discard them?";

/// The user's accent colour palette as "#rrggbb" strings, from the lightest to the darkest:
/// Light3, Light2, Light1, Accent, Dark1, Dark2, Dark3. Empty if Windows does not provide one.
std::vector<std::string> systemAccentPalette();

} // namespace kompou::gui
