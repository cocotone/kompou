// kompou-gui on Linux: the replacement of the root's gui/Native.cpp, the
// functions of gui/Native.h with GTK 3 and GIO, and the dialog of MessageBoxW (MessageBox.cpp).
//
//   Windows (gui/Native.cpp)               Linux (here)
//   IFileOpenDialog                        GtkFileChooserNative (the desktop portal's dialog where there is one)
//   the Documents known folder             the XDG documents folder (xdg-user-dirs), else the home folder
//   ShellExecuteW "open"                   GIO: the default application of the URL or the file's type
//   explorer.exe /select                   the file manager over D-Bus (org.freedesktop.FileManager1.ShowItems: Files,
//                                          Dolphin, Nemo, ...), else the folder opened as above
//   code.cmd -g, the "edit" verb, Notepad  code -g (on PATH), else the default application for text/plain
//   the icon resource on the window        the PNGs of src/res/kompou.ico (embedded) on the window; the desktop file's
//                                          icon (share/icons/hicolor) in the dock and the switcher
//   DWM dark mode, caption colour          GTK's dark variant of the theme (gtk-application-prefer-dark-theme), which
//                                          is also the page's prefers-color-scheme in WebKitGTK
//   the dark mode setting of Windows       the desktop portal's color-scheme (org.freedesktop.appearance), else the
//                                          GTK theme (a dark one, or the dark variant asked for in settings.ini)
//   the accent palette in the registry     the desktop portal's accent-color and lighter / darker shades of it
//
// The functions run on the message thread (GTK's main loop). GTK and the Win32 compatibility layer's <windows.h>
// declare some of the same names (TRUE, FALSE, and X11's None and Status through WebKitGTK), so nothing here includes
// <windows.h>.
#include "gui/Native.h"

#include "IcoPng.h"
#include "LinuxApp.h"
#include "core/Process.h"

#include <gio/gio.h>
#include <gtk/gtk.h>

#include <sys/stat.h>

#include <cmath>
#include <cstdio>
#include <cstring>
#include <functional>
#include <string>
#include <utility>
#include <vector>

// src/res/kompou.ico, embedded by porting/linux/common/Gui.cmake.
extern const unsigned char kompou_gui_icon_ico[];
extern const unsigned long long kompou_gui_icon_ico_size;

namespace kompou::gui {

namespace {

/// Starts a program without waiting for it: its output goes nowhere, and GLib reaps it when it ends.
bool spawnDetached(const std::string& program, const std::vector<std::string>& args) {
    std::vector<char*> argv;
    argv.push_back(const_cast<char*>(program.c_str()));
    for (auto& a : args) argv.push_back(const_cast<char*>(a.c_str()));
    argv.push_back(nullptr);
    GError* error = nullptr;
    bool ok = g_spawn_async(nullptr, argv.data(), nullptr,
                            GSpawnFlags(G_SPAWN_SEARCH_PATH | G_SPAWN_STDOUT_TO_DEV_NULL | G_SPAWN_STDERR_TO_DEV_NULL),
                            nullptr, nullptr, nullptr, &error);
    g_clear_error(&error);
    return ok;
}

/// file:///... for an absolute path (percent-encoded as GIO wants it).
std::string fileUri(const std::string& path) {
    gchar* uri = g_filename_to_uri(path.c_str(), nullptr, nullptr);
    std::string out = uri ? uri : "";
    g_free(uri);
    return out;
}

bool launchUri(const std::string& uri) {
    GError* error = nullptr;
    bool ok = g_app_info_launch_default_for_uri(uri.c_str(), nullptr, &error);
    g_clear_error(&error);
    return ok;
}

// ---- the desktop portal's settings (org.freedesktop.portal.Settings) ------------------------------------------------

GDBusConnection* sessionBus() {
    static GDBusConnection* bus = [] {
        GError* error = nullptr;
        GDBusConnection* b = g_bus_get_sync(G_BUS_TYPE_SESSION, nullptr, &error);
        g_clear_error(&error);
        return b;
    }();
    return bus;
}

/// A value of the portal's settings, or null (no session bus, no portal, no such setting). ReadOne is the portal's
/// method since version 2; Read, the older one, wraps the value in one more variant.
GVariant* portalSetting(const char* ns, const char* key) {
    GDBusConnection* bus = sessionBus();
    if (!bus) return nullptr;
    GVariant* reply = nullptr;
    for (const char* method : {"ReadOne", "Read"}) {
        GError* error = nullptr;
        reply = g_dbus_connection_call_sync(bus, "org.freedesktop.portal.Desktop", "/org/freedesktop/portal/desktop",
                                            "org.freedesktop.portal.Settings", method, g_variant_new("(ss)", ns, key),
                                            G_VARIANT_TYPE("(v)"), G_DBUS_CALL_FLAGS_NONE, 1000, nullptr, &error);
        bool noPortal = error && (g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_SERVICE_UNKNOWN) ||
                                  g_error_matches(error, G_DBUS_ERROR, G_DBUS_ERROR_NAME_HAS_NO_OWNER) ||
                                  g_error_matches(error, G_IO_ERROR, G_IO_ERROR_TIMED_OUT));
        g_clear_error(&error);
        if (reply || noPortal) break;
    }
    if (!reply) return nullptr;
    GVariant* value = nullptr;
    g_variant_get(reply, "(v)", &value);
    g_variant_unref(reply);
    while (value && g_variant_is_of_type(value, G_VARIANT_TYPE_VARIANT)) {
        GVariant* inner = g_variant_get_variant(value);
        g_variant_unref(value);
        value = inner;
    }
    return value;
}

/// The portal's color-scheme: 1 prefers dark, 2 prefers light, 0 (or no portal) no preference.
int portalColorScheme() {
    GVariant* v = portalSetting("org.freedesktop.appearance", "color-scheme");
    int scheme = v && g_variant_is_of_type(v, G_VARIANT_TYPE_UINT32) ? int(g_variant_get_uint32(v)) : 0;
    if (v) g_variant_unref(v);
    return scheme;
}

/// Whether GTK's own settings ask for a dark look, as they were before setWindowTheme changed them: the dark variant
/// asked for (settings.ini, GTK_THEME=Adwaita:dark) or a dark theme by its name (Adwaita-dark, Yaru-dark, ...).
bool gtkSettingsDark() {
    static const bool dark = [] {
        GtkSettings* settings = gtk_settings_get_default();
        if (!settings) return false;
        gboolean preferDark = FALSE;
        gchar* theme = nullptr;
        g_object_get(settings, "gtk-application-prefer-dark-theme", &preferDark, "gtk-theme-name", &theme, nullptr);
        bool byName = false;
        if (theme) {
            gchar* lower = g_ascii_strdown(theme, -1);
            byName = std::strstr(lower, "-dark") || g_str_has_suffix(lower, ":dark") || g_str_has_suffix(lower, "_dark");
            g_free(lower);
        }
        g_free(theme);
        const char* env = g_getenv("GTK_THEME");
        bool byEnv = env && g_str_has_suffix(env, ":dark");
        return preferDark || byName || byEnv;
    }();
    return dark;
}

void setPreferDark(bool dark) {
    gtkSettingsDark();  // the settings as they were, before the first change
    if (GtkSettings* settings = gtk_settings_get_default())
        g_object_set(settings, "gtk-application-prefer-dark-theme", dark ? TRUE : FALSE, nullptr);
}

/// The user chose the theme in the app (setWindowTheme): the desktop's changes wait until the choice is the system's again.
bool themeChosen = false;

/// Follows the portal's color-scheme while kompou-gui runs: GTK 3 does not, and the page follows GTK (its
/// prefers-color-scheme), which then tells setWindowTheme.
void followColorScheme() {
    static bool subscribed = false;
    GDBusConnection* bus = sessionBus();
    if (subscribed || !bus) return;
    subscribed = true;
    g_dbus_connection_signal_subscribe(
        bus, "org.freedesktop.portal.Desktop", "org.freedesktop.portal.Settings", "SettingChanged",
        "/org/freedesktop/portal/desktop", "org.freedesktop.appearance", G_DBUS_SIGNAL_FLAGS_MATCH_ARG0_NAMESPACE,
        [](GDBusConnection*, const gchar*, const gchar*, const gchar*, const gchar*, GVariant* parameters, gpointer) {
            const gchar* ns = nullptr;
            const gchar* key = nullptr;
            GVariant* value = nullptr;
            g_variant_get(parameters, "(&s&sv)", &ns, &key, &value);
            if (std::strcmp(ns, "org.freedesktop.appearance") == 0 && std::strcmp(key, "color-scheme") == 0 &&
                g_variant_is_of_type(value, G_VARIANT_TYPE_UINT32)) {
                guint32 scheme = g_variant_get_uint32(value);
                if (!themeChosen) setPreferDark(scheme == 1 || (scheme == 0 && gtkSettingsDark()));
            }
            if (value) g_variant_unref(value);
        },
        nullptr, nullptr);
}

/// The colour (r, g, b in 0..1) mixed with `with` (1 white, 0 black) by `amount`, as "#rrggbb".
std::string mix(const double rgb[3], double with, double amount) {
    auto channel = [&](double v) { return int(std::lround((v * (1 - amount) + with * amount) * 255)); };
    char hex[8];
    std::snprintf(hex, sizeof hex, "#%02x%02x%02x", channel(rgb[0]), channel(rgb[1]), channel(rgb[2]));
    return hex;
}

// ---- revealing a file -----------------------------------------------------------------------------------------------

/// The parent folder of a path, opened with its default application (the file manager): what is left when no file
/// manager answers on D-Bus.
void openParentFolder(const std::string& path) {
    gchar* dir = g_path_get_dirname(path.c_str());
    launchUri(fileUri(dir));
    g_free(dir);
}

} // namespace

std::optional<std::string> showOpenDialog(void* owner, FileDialogKind kind, const std::string& initialDir,
                                          const std::vector<std::string>& places) {
    const char* title = kind == FileDialogKind::Definition ? "Open a package definition"
                        : kind == FileDialogKind::Package  ? "Open a Windows Installer package"
                        : kind == FileDialogKind::Practice ? "Add a practice"
                        : kind == FileDialogKind::Folder   ? "Choose a folder"
                                                           : "Choose a file";
    GtkFileChooserNative* dialog = gtk_file_chooser_native_new(
        title, owner ? GTK_WINDOW(owner) : nullptr,
        kind == FileDialogKind::Folder ? GTK_FILE_CHOOSER_ACTION_SELECT_FOLDER : GTK_FILE_CHOOSER_ACTION_OPEN, "_Open",
        "_Cancel");
    GtkFileChooser* chooser = GTK_FILE_CHOOSER(dialog);
    gtk_file_chooser_set_local_only(chooser, TRUE);
    auto addFilter = [&](const char* name, std::initializer_list<const char*> patterns) {
        GtkFileFilter* filter = gtk_file_filter_new();
        gtk_file_filter_set_name(filter, name);
        for (const char* p : patterns) gtk_file_filter_add_pattern(filter, p);
        gtk_file_chooser_add_filter(chooser, filter);  // the chooser takes the filter
    };
    // GTK 3's patterns are case-sensitive: [mM] for both (packages made on Windows are often *.MSI).
    switch (kind) {
        case FileDialogKind::Definition:
            addFilter("Package definitions (*.ts, *.mts, *.cts, *.js, *.mjs, *.cjs, *.json)",
                      {"*.[tT][sS]", "*.[mM][tT][sS]", "*.[cC][tT][sS]", "*.[jJ][sS]", "*.[mM][jJ][sS]", "*.[cC][jJ][sS]",
                       "*.[jJ][sS][oO][nN]"});
            break;
        case FileDialogKind::Package:
            addFilter("Windows Installer packages (*.msi)", {"*.[mM][sS][iI]"});
            break;
        case FileDialogKind::AnyFile:
        case FileDialogKind::Folder:
            break;
        case FileDialogKind::Practice:
            addFilter("Practices (*.json)", {"*.[jJ][sS][oO][nN]"});
            break;
    }
    if (!initialDir.empty()) gtk_file_chooser_set_current_folder(chooser, initialDir.c_str());
    // The recent folders in the sidebar. GTK's own dialog shows them; a desktop portal's dialog may leave them out.
    for (const auto& place : places) gtk_file_chooser_add_shortcut_folder(chooser, place.c_str(), nullptr);
    // Modal over the window, as the Windows dialog is: gtk_native_dialog_run runs the main loop until it closes.
    std::optional<std::string> result;
    if (gtk_native_dialog_run(GTK_NATIVE_DIALOG(dialog)) == GTK_RESPONSE_ACCEPT) {
        if (gchar* file = gtk_file_chooser_get_filename(chooser)) {
            result = file;
            g_free(file);
        }
    }
    g_object_unref(dialog);
    return result;
}

void shellOpen(const std::string& target) {
    // A URL (https:, mailto:) as it is; anything else is a path.
    const char* colon = std::strchr(target.c_str(), ':');
    bool isUrl = colon && colon - target.c_str() > 1 && target[0] != '/';
    std::string uri = isUrl ? target : fileUri(target);
    if (uri.empty() || !launchUri(uri)) spawnDetached("xdg-open", {target});
}

void revealInExplorer(const std::string& path) {
    GDBusConnection* bus = sessionBus();
    std::string uri = fileUri(path);
    if (!bus || uri.empty()) {
        openParentFolder(path);
        return;
    }
    GVariantBuilder uris;
    g_variant_builder_init(&uris, G_VARIANT_TYPE("as"));
    g_variant_builder_add(&uris, "s", uri.c_str());
    g_dbus_connection_call(
        bus, "org.freedesktop.FileManager1", "/org/freedesktop/FileManager1", "org.freedesktop.FileManager1", "ShowItems",
        g_variant_new("(ass)", &uris, ""), nullptr, G_DBUS_CALL_FLAGS_NONE, 5000, nullptr,
        [](GObject* source, GAsyncResult* result, gpointer data) {
            auto* path = static_cast<std::string*>(data);
            GError* error = nullptr;
            GVariant* reply = g_dbus_connection_call_finish(G_DBUS_CONNECTION(source), result, &error);
            if (reply) g_variant_unref(reply);
            else openParentFolder(*path);
            g_clear_error(&error);
            delete path;
        },
        new std::string(path));
}

void openInEditor(const std::string& path, int line) {
    std::string code = findOnPath("code");
    if (!code.empty() && spawnDetached(code, {"-g", path + ":" + std::to_string(line > 0 ? line : 1)})) return;
    // The default text editor (the line is lost, as with the Windows "edit" verb).
    if (GAppInfo* editor = g_app_info_get_default_for_type("text/plain", FALSE)) {
        GFile* file = g_file_new_for_path(path.c_str());
        GList files = {file, nullptr, nullptr};
        GError* error = nullptr;
        bool ok = g_app_info_launch(editor, &files, nullptr, &error);
        g_clear_error(&error);
        g_object_unref(file);
        g_object_unref(editor);
        if (ok) return;
    }
    spawnDetached("xdg-open", {path});
}

long long fileTimeMs(const std::string& path) {
    struct stat st {};
    if (stat(path.c_str(), &st) != 0) return -1;
    return static_cast<long long>(st.st_mtim.tv_sec) * 1000 + st.st_mtim.tv_nsec / 1000000;
}

void setWindowIcon(void* window) {
    if (!window) return;
    GList* icons = nullptr;
    for (const auto& image : icoPngImages(kompou_gui_icon_ico, std::size_t(kompou_gui_icon_ico_size))) {
        GdkPixbufLoader* loader = gdk_pixbuf_loader_new_with_type("png", nullptr);
        if (!loader) break;
        if (gdk_pixbuf_loader_write(loader, image.data, image.length, nullptr) && gdk_pixbuf_loader_close(loader, nullptr)) {
            if (GdkPixbuf* pixbuf = gdk_pixbuf_loader_get_pixbuf(loader))
                icons = g_list_append(icons, g_object_ref(pixbuf));
        } else {
            gdk_pixbuf_loader_close(loader, nullptr);
        }
        g_object_unref(loader);
    }
    if (icons) {
        gtk_window_set_icon_list(GTK_WINDOW(window), icons);  // X11 (_NET_WM_ICON); on Wayland the desktop file's
        g_list_free_full(icons, g_object_unref);
    }
}

bool systemUsesDarkTheme() {
    followColorScheme();
    int scheme = portalColorScheme();
    return scheme == 1 || (scheme == 0 && gtkSettingsDark());
}

void setWindowTheme(void* window, bool dark, bool chosen) {
    // The window's title bar and decorations are GTK's (client-side on GNOME): the theme's dark variant, which
    // WebKitGTK also gives the page as prefers-color-scheme. GTK has the setting for the whole application, and
    // kompou-gui has one window. With the system's theme, `dark` can still be the choice before: the page asked GTK.
    (void)window;
    themeChosen = chosen;
    setPreferDark(chosen ? dark : systemUsesDarkTheme());
}

bool confirmDiscard(void* window, const std::string& question) {
    static bool asking = false;
    if (asking) return false;
    asking = true;
    GtkWidget* dialog = gtk_message_dialog_new(GTK_WINDOW(window), GTK_DIALOG_MODAL, GTK_MESSAGE_WARNING, GTK_BUTTONS_NONE,
                                               "%s", question.c_str());
    gtk_window_set_title(GTK_WINDOW(dialog), "Kompou");
    gtk_dialog_add_buttons(GTK_DIALOG(dialog), "_Cancel", GTK_RESPONSE_CANCEL, "_Discard Changes", GTK_RESPONSE_ACCEPT,
                           nullptr);
    gtk_dialog_set_default_response(GTK_DIALOG(dialog), GTK_RESPONSE_CANCEL);
    gint response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    asking = false;
    return response == GTK_RESPONSE_ACCEPT;
}

void askBeforeClosing(void* window, std::function<bool()> unsaved) {
    if (!window) return;
    static std::function<bool()> unsavedChanges;
    unsavedChanges = std::move(unsaved);
    // Without a handler of delete-event, GTK destroys the window, which ends the app (choc).
    g_signal_connect(G_OBJECT(window), "delete-event",
                     G_CALLBACK(+[](GtkWidget* widget, GdkEvent*, gpointer) -> gboolean {
                         // TRUE: handled, the window stays
                         return unsavedChanges() && !confirmDiscard(widget, closeQuestion) ? TRUE : FALSE;
                     }),
                     nullptr);
}

std::vector<std::string> systemAccentPalette() {
    // The portal's accent-color (GNOME 47+, KDE Plasma): (r, g, b) in 0..1; a value out of the range means none.
    GVariant* v = portalSetting("org.freedesktop.appearance", "accent-color");
    double rgb[3] = {-1, -1, -1};
    if (v && g_variant_is_of_type(v, G_VARIANT_TYPE("(ddd)"))) g_variant_get(v, "(ddd)", &rgb[0], &rgb[1], &rgb[2]);
    if (v) g_variant_unref(v);
    for (double c : rgb)
        if (c < 0 || c > 1) return {};
    // Light3, Light2, Light1, Accent, Dark1, Dark2, Dark3: Windows gives these; the portal gives the accent only, so
    // the shades are the accent mixed with white and black (as on macOS).
    return {mix(rgb, 1, 0.7), mix(rgb, 1, 0.45), mix(rgb, 1, 0.2), mix(rgb, 0, 0),
            mix(rgb, 0, 0.15), mix(rgb, 0, 0.45), mix(rgb, 0, 0.7)};
}

int alert(const std::string& caption, const std::string& text, bool critical, bool yesNo) {
    if (!gtk_init_check(nullptr, nullptr)) {
        std::fprintf(stderr, "%s: %s\n", caption.c_str(), text.c_str());
        return 0;
    }
    GtkWidget* dialog = gtk_message_dialog_new(nullptr, GTK_DIALOG_MODAL, critical ? GTK_MESSAGE_ERROR : GTK_MESSAGE_INFO,
                                               yesNo ? GTK_BUTTONS_YES_NO : GTK_BUTTONS_OK, "%s", text.c_str());
    gtk_window_set_title(GTK_WINDOW(dialog), caption.c_str());
    gint response = gtk_dialog_run(GTK_DIALOG(dialog));
    gtk_widget_destroy(dialog);
    return yesNo ? (response == GTK_RESPONSE_YES ? 1 : 0) : 1;
}

} // namespace kompou::gui
