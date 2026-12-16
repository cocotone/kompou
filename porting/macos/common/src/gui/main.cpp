// kompou-gui on macOS: the replacement of the root's gui/main.cpp.
//
//   kompou-gui [installer.ts | package.msi]          (kompou-gui.app/Contents/MacOS/kompou-gui)
//   open -a kompou-gui.app --args <path>
//
// As on Windows: the first argument (made absolute) is opened at start; the message loop runs until the window
// closes; the process then ends without waiting for the worker thread, which may still run a long job.
#include "MacApp.h"
#include "gui/GuiApp.h"

#include <choc/gui/choc_MessageLoop.h>

#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <string>

int main(int argc, char** argv) {
    std::string initialPath;
    for (int i = 1; i < argc; ++i) {
        // Finder passed a process serial number to apps of old macOS versions; it is not a file.
        if (std::strncmp(argv[i], "-psn_", 5) == 0) continue;
        std::error_code ec;
        auto p = std::filesystem::absolute(std::filesystem::u8path(argv[i]), ec);
        initialPath = ec ? std::string(argv[i]) : p.u8string();
        break;
    }

    choc::messageloop::initialise();
    int exitCode = 0;
    {
        kompou::gui::App app(initialPath);
        kompou::gui::installApplicationMenu([&app](const std::string& command) { app.command(command); });
        if (app.start()) choc::messageloop::run();
        else exitCode = 1;
    }
    std::_Exit(exitCode);
}
