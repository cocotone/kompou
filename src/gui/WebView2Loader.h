// Which WebView2Loader.dll choc::ui::WebView uses. Include this before <choc/gui/choc_WebView.h>.
//
// choc embeds the loader for x64 and ARM64 and loads it from memory. For any other CPU it embeds the
// x64 one, which a 32-bit process cannot load, so the x86 build supplies its own through choc's
// CHOC_FIND_WEBVIEW2LOADER_DLL hook. That hook takes a choc::file::DynamicLibrary (a DLL loaded from
// a file), so the x86 loader is written to disk first (see WebView2Loader.cpp).
//
// Either way, CHOC_FIND_WEBVIEW2LOADER_DLL then evaluates to a loaded choc::ui::WebViewDLL (false if
// loading failed), so GuiApp can call the loader itself before it creates the WebView.
#pragma once

#if defined(_M_IX86)
// windows.h first: without it, choc_DynamicLibrary.h declares LoadLibraryA & co. itself with
// /alternatename pragmas that use undecorated names, which do not link on x86 (_LoadLibraryA@4).
#include <windows.h>
#include <choc/platform/choc_DynamicLibrary.h>

namespace kompou::gui {

/// Loads the x86 WebView2Loader.dll embedded in this executable. It is written to
/// %LOCALAPPDATA%\Kompou\WebView2Loader-<version>-x86.dll (again if the file there differs) and
/// loaded from there. Returns an empty library on failure.
choc::file::DynamicLibrary loadWebView2LoaderX86();

} // namespace kompou::gui

#define CHOC_FIND_WEBVIEW2LOADER_DLL ::kompou::gui::loadWebView2LoaderX86()
#endif
