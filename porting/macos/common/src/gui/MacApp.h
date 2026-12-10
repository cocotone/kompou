// kompou-gui on macOS: what main.cpp needs from Native.mm beyond gui/Native.h.
#pragma once

#include <string>

namespace kompou::gui {

/// An alert over the application (NSAlert): OK, or Yes and No (true for Yes). For MessageBoxW (MessageBox.cpp).
int alert(const std::string& caption, const std::string& text, bool critical, bool yesNo);

/// The application menu (About / Hide / Quit, Edit, Window). Call after choc::messageloop::initialise().
void installApplicationMenu();

} // namespace kompou::gui
