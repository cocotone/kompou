// kompou-gui - the Editor and Previewer for Kompou packages.
//
//   kompou-gui.exe [installer.ts | package.msi]
//
// Editor: open a package definition, edit it, build it, and see the diagnostics.
// Previewer: open any .msi (or the one just built) and see what it does to the system, without
// installing it: files, registry, shortcuts, services, custom actions, dialogs and more.
#include "core/Text.h"
#include "gui/GuiApp.h"

#include <choc/gui/choc_DesktopWindow.h>
#include <choc/gui/choc_MessageLoop.h>

#include <windows.h>
#include <shellapi.h>

#include <filesystem>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR, int) {
    std::string initialPath;
    int argc = 0;
    if (wchar_t** argv = CommandLineToArgvW(GetCommandLineW(), &argc)) {
        if (argc > 1) {
            std::error_code ec;
            auto p = std::filesystem::absolute(argv[1], ec);
            initialPath = kompou::narrow(ec ? std::wstring(argv[1]) : p.wstring());
        }
        LocalFree(argv);
    }

    choc::ui::setWindowsDPIAwareness();
    choc::messageloop::initialise();
    int exitCode = 0;
    {
        kompou::gui::App app(initialPath);
        if (app.start()) choc::messageloop::run();
        else exitCode = 1;
    }
    // The worker thread may still be running a long job; end the process without waiting for it.
    ExitProcess(UINT(exitCode));
}
