#include "core/Diagnostics.h"

#include "core/Text.h"

#include <cstdio>

namespace kompou {

static const char* severityName(Severity s) {
    switch (s) {
    case Severity::Error: return "error";
    case Severity::Warning: return "warning";
    case Severity::Info: return "info";
    }
    return "?";
}

std::string formatDiagnostic(const Diagnostic& d) {
    std::string s = severityName(d.severity);
    if (!d.code.empty()) s += " " + d.code;
    if (!d.where.empty()) s += " at " + d.where;
    s += ": " + d.message;
    if (!d.fix.empty()) {
        // Indent continuation lines of the fix text.
        s += "\n  fix: " + replaceAll(d.fix, "\n", "\n       ");
    }
    return printable(s, true);  // names of a package can be in it
}

void printDiagnostics(const Diagnostics& diags, bool json) {
    for (auto& d : diags.items) {
        if (json) {
            std::string line = "{\"severity\":" + jsonQuote(severityName(d.severity)) + ",\"code\":" + jsonQuote(d.code) +
                               ",\"where\":" + jsonQuote(d.where) + ",\"message\":" + jsonQuote(d.message) +
                               ",\"fix\":" + jsonQuote(d.fix) + "}";
            fprintf(stderr, "%s\n", line.c_str());
        } else {
            fprintf(stderr, "%s\n", formatDiagnostic(d).c_str());
        }
    }
}

} // namespace kompou
