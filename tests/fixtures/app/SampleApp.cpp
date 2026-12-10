// A minimal desktop program for docs/cookbook/desktop-app.ts: it shows its command line (the
// document it was asked to open) in a message box. Its icon (resource 1) is the one the recipe
// uses for the shortcuts, the file type and Add/Remove Programs.
#include <windows.h>

#include <cwchar>

int WINAPI wWinMain(HINSTANCE, HINSTANCE, PWSTR commandLine, int) {
    wchar_t text[1024];
    if (commandLine && *commandLine) {
        swprintf_s(text, L"Kompou sample application\n\nOpened: %ls", commandLine);
    } else {
        swprintf_s(text, L"Kompou sample application");
    }
    MessageBoxW(nullptr, text, L"Kompou Sample App", MB_OK | MB_ICONINFORMATION);
    return 0;
}
