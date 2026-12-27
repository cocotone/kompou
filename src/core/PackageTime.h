// The time that the writers of .pkg, .dmg, .deb and .rpm files put into a package.
#pragma once

#include <cstdint>
#include <cstdlib>
#include <ctime>
#include <optional>

namespace kompou {

/// The time written into a package: SOURCE_DATE_EPOCH (seconds since 1970) when it is set, so that
/// builds can be reproduced, otherwise now. nullopt when SOURCE_DATE_EPOCH is not a number.
inline std::optional<int64_t> packageTime() {
    const char* env = std::getenv("SOURCE_DATE_EPOCH");
    if (!env || !*env) return int64_t(std::time(nullptr));
    int64_t v = 0;
    for (const char* c = env; *c; ++c) {
        if (*c < '0' || *c > '9' || v > 0xFFFFFFFFll) return std::nullopt;
        v = v * 10 + (*c - '0');
    }
    if (v > 0xFFFFFFFFll) return std::nullopt;
    return v;
}

} // namespace kompou
