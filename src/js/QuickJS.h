#pragma once

#include <choc/javascript/choc_javascript.h>

namespace kompou::js {

/// Creates a QuickJS context (see QuickJS.cpp).
choc::javascript::Context createContext();

} // namespace kompou::js
