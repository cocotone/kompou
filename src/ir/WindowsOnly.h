// The declarations that only Windows Installer carries out (registry values, services, custom actions, ...). The checks
// of the other targets (pkg/Check, linuxpkg/Check) report them, each with a code and an advice of its own: a package
// never installs less than its .msi without saying so.
#pragma once

#include "ir/Model.h"

#include <string>
#include <vector>

namespace kompou::ir {

struct WindowsOnly {
    std::string where;  // where the definition has it
    std::string key;    // "registry"
    std::string what;   // "registry values"
};

/// Those of a feature (its conditions) and of a component with its files and folders.
std::vector<WindowsOnly> windowsOnly(const Feature& f);
std::vector<WindowsOnly> windowsOnly(const Component& c);
/// Those of the package itself.
std::vector<WindowsOnly> windowsOnly(const Package& p);

} // namespace kompou::ir
