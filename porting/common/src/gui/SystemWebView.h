// kompou-gui on macOS / Linux: included before the root's gui/GuiApp.cpp (-include; porting/<os>/common/Gui.cmake),
// which is compiled unchanged.
//
// GuiApp.cpp checks for WebView2 before it creates the window: CHOC_FIND_WEBVIEW2LOADER_DLL gives the loader, and the
// loader's GetAvailableCoreWebView2BrowserVersionString says whether the runtime is installed. On macOS / Linux the
// web view is the system's (WKWebView, part of macOS; WebKitGTK, the shared library of the distribution's package,
// which kompou-gui links: without it the program does not start at all). So the loader here is the system itself and
// the check answers "ready", which is the truth whenever kompou-gui runs. choc's WebView there does not use the macro.
#pragma once

#include <windows.h>
#include <objbase.h>  // CoInitializeEx, CoTaskMemFree: Windows' <windows.h> brings them

#include <cstdlib>
#include <cstring>
#include <cwchar>

#ifdef __linux__
// choc's DesktopWindow uses GTK on Linux without including it (its MessageLoop and WebView do), and GuiApp.cpp includes
// the window first.
#include <gtk/gtk.h>
#endif

namespace kompou::porting {

/// GetAvailableCoreWebView2BrowserVersionString for the system web view: its name, in memory CoTaskMemFree frees.
inline HRESULT STDAPICALLTYPE systemWebViewVersion(PCWSTR, LPWSTR* version) {
    if (!version) return E_POINTER;
#ifdef __APPLE__
    static const wchar_t name[] = L"WKWebView";
#else
    static const wchar_t name[] = L"WebKitGTK";
#endif
    *version = static_cast<LPWSTR>(std::malloc(sizeof name));
    if (!*version) return E_OUTOFMEMORY;
    std::memcpy(*version, name, sizeof name);
    return S_OK;
}

/// What CHOC_FIND_WEBVIEW2LOADER_DLL evaluates to in GuiApp.cpp: always loaded; its one function is the version.
struct SystemWebView {
    explicit operator bool() const { return true; }
    void* findFunction(const char* name) const {
        return std::strcmp(name, "GetAvailableCoreWebView2BrowserVersionString") == 0
                   ? reinterpret_cast<void*>(&systemWebViewVersion)
                   : nullptr;
    }
};

} // namespace kompou::porting

#define CHOC_FIND_WEBVIEW2LOADER_DLL ::kompou::porting::SystemWebView()
