// Parses the definition JSON (what installer.ts's defineProduct() evaluates to,
// see types/msi.d.ts) into the IR. Unknown keys are errors so that typos are
// caught early; relative paths are resolved against `baseDir`.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <string>

namespace kompou::ir {

bool packageFromJson(const std::string& json, const std::string& baseDir, Package& out, Diagnostics& diags);

} // namespace kompou::ir
