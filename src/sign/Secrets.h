// Secrets for the signing tools. signing.json names environment variables (passwordEnv, ...); their
// values are read here right before a tool runs and are handed to the tool through its environment
// whenever the tool can read them from there (jsign's `env:NAME`). Kompou writes a secret to a file only
// for rcodesign, which reads a .p12 password from nowhere else but its command line, and for gpg (passphraseEnv): a file that only the
// user can read, removed when the run ends (sign/Signer.h). Every value read here is masked in what Kompou prints: its log lines, the command lines it
// shows and the output of the tools.
#pragma once

#include "core/Diagnostics.h"

#include <optional>
#include <string>
#include <vector>

namespace kompou::sign {

/// The value of an environment variable (UTF-8), or nullopt when it is not set.
std::optional<std::string> getEnvironment(const std::string& name);

class Secrets {
public:
    /// Reads the secret in environment variable `name`; reports KOMPOU0406 when it is not set or empty.
    std::optional<std::string> read(const std::string& name, const std::string& where, Diagnostics& d);
    /// Registers a value that must not appear in output.
    void add(const std::string& value);
    /// `text` with every registered value replaced by "***".
    std::string mask(std::string text) const;

private:
    std::vector<std::string> values_;
};

} // namespace kompou::sign
