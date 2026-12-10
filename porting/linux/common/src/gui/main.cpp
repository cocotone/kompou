// kompou-gui on Linux: the replacement of the root's gui/main.cpp.
//
//   kompou-gui [installer.ts | package.msi]
//
// As on Windows: the first argument (made absolute) is opened at start; the message loop runs until the window
// closes; the process then ends without waiting for the worker thread, which may still run a long job.
//
// The program's name is kompou-gui, the name of its desktop file (share/applications/kompou-gui.desktop): the window's
// class on X11 and its application ID on Wayland, by which the desktop shows the file's name and icon for the window.
#include "gui/GuiApp.h"

#include <choc/gui/choc_MessageLoop.h>

#include <gtk/gtk.h>

#include <cstdio>
#include <cstdlib>
#include <filesystem>
#include <string>

int main(int argc, char** argv) {
    g_set_prgname("kompou-gui");
    g_set_application_name("Kompou");
    // GTK takes its own options (--display, ...) out of the arguments.
    if (!gtk_init_check(&argc, &argv)) {
        std::fprintf(stderr, "kompou-gui: cannot open a display. kompou-gui needs a graphical session (Wayland or X11: "
                             "WAYLAND_DISPLAY or DISPLAY).\n");
        return 1;
    }

    std::string initialPath;
    if (argc > 1) {
        std::error_code ec;
        auto p = std::filesystem::absolute(std::filesystem::u8path(argv[1]), ec);
        initialPath = ec ? std::string(argv[1]) : p.u8string();
    }

    choc::messageloop::initialise();
    int exitCode = 0;
    {
        kompou::gui::App app(initialPath);
        if (app.start()) choc::messageloop::run();
        else exitCode = 1;
    }
    std::_Exit(exitCode);
}
