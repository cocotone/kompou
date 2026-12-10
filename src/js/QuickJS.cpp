// The single translation unit that compiles QuickJS (bundled with choc).
// Shared by the kompou CLI (definition evaluation) and the custom action host DLL.
#include "js/QuickJS.h"

#include <choc/javascript/choc_javascript_QuickJS.h>

namespace kompou::js {

// choc defines createQuickJSContext() inline, so it is wrapped in an out-of-line
// function that other translation units can link against.
choc::javascript::Context createContext() { return choc::javascript::createQuickJSContext(); }

} // namespace kompou::js
