// kompou-gui on Linux: what main.cpp and MessageBox.cpp need from Native.cpp beyond gui/Native.h.
#pragma once

#include <string>

namespace kompou::gui {

/// A message dialog (GtkMessageDialog): OK, or Yes and No (true for Yes). For MessageBoxW (MessageBox.cpp). Without a
/// display, the message goes to stderr and the answer is No.
int alert(const std::string& caption, const std::string& text, bool critical, bool yesNo);

} // namespace kompou::gui
