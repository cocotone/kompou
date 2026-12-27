// kompou - build installers for Windows, macOS and Linux from TypeScript.
#include "cli/Commands.h"

#include "core/Text.h"

#include <windows.h>

#include <cstdio>
#include <string>
#include <vector>

int wmain(int argc, wchar_t** argv) {
    SetConsoleOutputCP(CP_UTF8);
    std::vector<std::string> args;
    for (int i = 1; i < argc; ++i) args.push_back(kompou::narrow(argv[i]));
    return kompou::cli::run(args);
}
