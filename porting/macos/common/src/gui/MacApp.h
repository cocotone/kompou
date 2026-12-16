// kompou-gui on macOS: what main.cpp needs from Native.mm beyond gui/Native.h.
#pragma once

#include <functional>
#include <string>

namespace kompou::gui {

/// An alert over the application (NSAlert): OK, or Yes and No (true for Yes). For MessageBoxW (MessageBox.cpp).
int alert(const std::string& caption, const std::string& text, bool critical, bool yesNo);

/// The application menu (About / Check for Updates / Hide / Quit, Edit, Window, Help). `command` gets the commands of
/// the page's Help menu (App::command): "about", "updates", "documentation", ... Call after
/// choc::messageloop::initialise().
void installApplicationMenu(std::function<void(const std::string&)> command);

} // namespace kompou::gui
