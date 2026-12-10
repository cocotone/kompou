// Lint rules that run on the IR before the MSI is built.
//
// The main goal is "declarative first": custom actions that re-implement what a
// standard table already does get a warning that names the table to use.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

namespace kompou::lint {

void run(const ir::Package& pkg, Diagnostics& diags);

} // namespace kompou::lint
