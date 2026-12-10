// Diagnostics: every error or warning carries a stable code, the location in the
// definition (a JSON-path-like string such as `components.App.files[0]`),
// what is wrong, and how to fix it. The fix text is mandatory so that both
// humans and AI agents can act on the message without searching elsewhere.
#pragma once

#include <stdexcept>
#include <string>
#include <vector>

namespace kompou {

enum class Severity { Error, Warning, Info };

struct Diagnostic {
    Severity severity = Severity::Error;
    std::string code;     // e.g. "KOMPOU1001", "ICE03", "LINT-CA001"
    std::string where;    // e.g. "components.App.files[0]" (may be empty)
    std::string message;  // what is wrong
    std::string fix;      // how to fix it
};

class Diagnostics {
public:
    void error(std::string code, std::string where, std::string message, std::string fix) {
        items.push_back({Severity::Error, std::move(code), std::move(where), std::move(message), std::move(fix)});
    }
    void warning(std::string code, std::string where, std::string message, std::string fix) {
        items.push_back({Severity::Warning, std::move(code), std::move(where), std::move(message), std::move(fix)});
    }
    void info(std::string code, std::string where, std::string message, std::string fix = {}) {
        items.push_back({Severity::Info, std::move(code), std::move(where), std::move(message), std::move(fix)});
    }
    void add(Diagnostic d) { items.push_back(std::move(d)); }

    bool hasErrors() const {
        for (auto& d : items)
            if (d.severity == Severity::Error) return true;
        return false;
    }
    size_t count(Severity s) const {
        size_t n = 0;
        for (auto& d : items) n += d.severity == s;
        return n;
    }

    std::vector<Diagnostic> items;
};

/// Formats one diagnostic for the terminal:
///   error KOMPOU1001 at components.App: <message>
///     fix: <fix>
std::string formatDiagnostic(const Diagnostic& d);

/// Prints all diagnostics to stderr (or as JSON lines when json=true).
void printDiagnostics(const Diagnostics& diags, bool json);

/// Thrown when a step cannot continue. Carries a full diagnostic.
struct FatalError : std::runtime_error {
    explicit FatalError(Diagnostic d) : std::runtime_error(d.message), diag(std::move(d)) {}
    FatalError(std::string code, std::string message, std::string fix)
        : FatalError(Diagnostic{Severity::Error, std::move(code), {}, std::move(message), std::move(fix)}) {}
    Diagnostic diag;
};

} // namespace kompou
