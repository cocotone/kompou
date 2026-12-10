// kompou-gui on Linux: MessageBoxW, for the start-up errors of the root's gui/GuiApp.cpp (App::start). MB_OK or
// MB_YESNO, with MB_ICONERROR or without; anything else fails with ERROR_INVALID_PARAMETER. The dialog is GTK's
// (Native.cpp), which does not include <windows.h>.
#include "LinuxApp.h"

#include "core/Text.h"

#include <windows.h>

extern "C" int WINAPI MessageBoxW(HWND, LPCWSTR text, LPCWSTR caption, UINT type) {
    UINT buttons = type & 0xF, icon = type & 0xF0;
    if ((buttons != MB_OK && buttons != MB_YESNO) || (icon != 0 && icon != MB_ICONERROR) || (type & ~0xFFu)) {
        SetLastError(ERROR_INVALID_PARAMETER);
        return 0;
    }
    bool yes = kompou::gui::alert(kompou::narrow(caption ? caption : L""), kompou::narrow(text ? text : L""),
                                 icon == MB_ICONERROR, buttons == MB_YESNO) != 0;
    return buttons == MB_YESNO ? (yes ? IDYES : IDNO) : IDOK;
}
