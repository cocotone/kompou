#pragma once

#include <string>
#include <utility>
#include <vector>

namespace kompou {

struct ProcessResult {
    int exitCode = -1;
    std::string output;  // stdout + stderr
};

/// Runs `exe` with `args` (each quoted as needed) and waits for it to finish.
/// Throws FatalError if the process cannot be started.
ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args);

/// Variables added to (or replacing those of) the environment of a child process.
using EnvironmentOverrides = std::vector<std::pair<std::string, std::string>>;

/// runProcess with extra environment variables for the child (the signing tools read secrets from there,
/// so that they are never on the command line).
ProcessResult runProcess(const std::string& exe, const std::vector<std::string>& args, const EnvironmentOverrides& env);

/// Searches PATH for `name` (e.g. "esbuild.exe"). Returns empty string if not found.
std::string findOnPath(const std::string& name);

/// Directory containing the running executable.
std::string executableDir();

} // namespace kompou
