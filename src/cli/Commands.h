#pragma once

#include "core/Diagnostics.h"

#include <map>
#include <optional>
#include <string>
#include <vector>

namespace kompou::cli {

struct ParsedArgs {
    std::vector<std::string> positional;
    std::map<std::string, std::optional<std::string>> options;

    bool has(const std::string& k) const { return options.count(k) != 0; }
    std::string get(const std::string& k, const std::string& def = {}) const {
        auto it = options.find(k);
        if (it == options.end() || !it->second) return def;
        return *it->second;
    }
};

int run(const std::vector<std::string>& args);

/// Prints diagnostics; returns 1 if there are errors, else 0.
int finishDiagnostics(const Diagnostics& d, bool json);

int cmdBuild(const ParsedArgs& a);
int cmdInit(const ParsedArgs& a);
int cmdInitFromPractice(const std::vector<std::string>& args);
int cmdStrings(const ParsedArgs& a);
int cmdStage(const ParsedArgs& a);
int cmdSign(const ParsedArgs& a);
int cmdPractices(const std::vector<std::string>& args);
int cmdTargets(const std::vector<std::string>& args);

} // namespace kompou::cli
