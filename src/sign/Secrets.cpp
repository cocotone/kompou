#include "sign/Secrets.h"

#include "core/Text.h"

#include <algorithm>
#include <cstdlib>

#ifdef _WIN32
#include <windows.h>
#endif

namespace kompou::sign {

std::optional<std::string> getEnvironment(const std::string& name) {
#ifdef _WIN32
    // The wide API: the ANSI environment would turn characters outside the code page into '?'.
    std::wstring wname = widen(name);
    DWORD n = GetEnvironmentVariableW(wname.c_str(), nullptr, 0);
    if (n == 0) return std::nullopt;
    std::wstring value(n, L'\0');
    n = GetEnvironmentVariableW(wname.c_str(), value.data(), n);
    value.resize(n);
    return narrow(value);
#else
    const char* v = std::getenv(name.c_str());
    if (!v) return std::nullopt;
    return std::string(v);
#endif
}

std::optional<std::string> Secrets::read(const std::string& name, const std::string& where, Diagnostics& d) {
    auto v = getEnvironment(name);
    if (!v || v->empty()) {
        d.error("KOMPOU0406", where, "the environment variable " + name + " is not set",
                "Set " + name + " to the secret before running kompou (in CI, from the secret store of the workflow).\n"
                "signing.json names the variable; the secret itself never goes into a file.");
        return std::nullopt;
    }
    add(*v);
    return v;
}

void Secrets::add(const std::string& value) {
    if (value.empty() || std::find(values_.begin(), values_.end(), value) != values_.end()) return;
    values_.push_back(value);
    // Longer values first, so that a value containing another is masked whole.
    std::sort(values_.begin(), values_.end(), [](const std::string& a, const std::string& b) { return a.size() > b.size(); });
}

std::string Secrets::mask(std::string text) const {
    for (auto& v : values_) text = replaceAll(text, v, "***");
    return text;
}

} // namespace kompou::sign
