// The example project that `kompou init` and kompou-gui's New installer… start a new installer with: an installer.ts
// that installs one file, for every target or for one. The one made from a practice is in practice/Generate.h.
#pragma once

#include "pipeline/BuildPipeline.h"

#include <optional>
#include <string>
#include <vector>

namespace kompou::project {

/// The example definition for one target, or for all of them (no target), with a new upgradeCode. That for all of them has the
/// experimental Linux targets only when this kompou has them.
std::string exampleInstaller(std::optional<pipeline::Target> target);

/// The README.txt that the example definition installs.
extern const char* const kExampleReadme;

/// The target to build first on this machine from a definition for all of them.
pipeline::Target hostTarget();

struct Created {
    std::string installer;            // the installer.ts written; empty when there are errors
    std::vector<std::string> errors;  // why nothing was made, one sentence each
};

/// Makes the folder `name` in the folder `location` (an absolute path) and writes a new project into it: installer.ts, the
/// msi.d.ts of this version, tsconfig.json and, when `readme` is given, the README.txt of the example definition. The files
/// never go into `location` itself, nor into a folder with files in it. The name is one that every system takes, since a
/// project moves between them.
Created createProject(const std::string& location, const std::string& name, const std::string& installerTs,
                      const char* readme = nullptr);

} // namespace kompou::project
