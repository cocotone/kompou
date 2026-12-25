#pragma once

#include "core/Diagnostics.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kompou::cli {

struct ParsedArgs {
    std::vector<std::string> positional;
    std::map<std::string, std::optional<std::string>> options;   // "-o" is "--out"; the last value of a repeated option
    std::map<std::string, std::vector<std::string>> values;      // every value, in order, for options given several times

    bool has(const std::string& k) const { return options.count(k) != 0; }
    std::string get(const std::string& k, const std::string& def = {}) const {
        auto it = options.find(k);
        if (it == options.end() || !it->second) return def;
        return *it->second;
    }
    std::vector<std::string> all(const std::string& k) const {
        auto it = values.find(k);
        return it == values.end() ? std::vector<std::string>{} : it->second;
    }
};

int run(const std::vector<std::string>& args);

/// Prints diagnostics; returns 1 if there are errors, else 0.
int finishDiagnostics(const Diagnostics& d, bool json);

/// Prints what is wrong with the command line and how the command is used; returns 2.
int usageError(const std::string& command, const std::string& message);

int cmdBuild(const ParsedArgs& a);
int cmdInit(const ParsedArgs& a);
int cmdStrings(const ParsedArgs& a);
int cmdStage(const ParsedArgs& a);
int cmdSign(const ParsedArgs& a);
int cmdPractices(const ParsedArgs& a);
int cmdTargets(const ParsedArgs& a);

} // namespace kompou::cli
