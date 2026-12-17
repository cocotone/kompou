#include "msi/ShortNames.h"

#include "core/Text.h"

namespace kompou::msi {

namespace {

bool isShortChar(char c) {
    if ((c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || (c >= '0' && c <= '9')) return true;
    // Characters allowed in 8.3 names besides letters/digits (no space, no + , ; = [ ]).
    return std::string_view("!#$%&'()-@^_`{}~").find(c) != std::string_view::npos;
}

} // namespace

bool isValidShortName(std::string_view name) {
    if (name.empty() || name == "." || name == "..") return false;
    auto dot = name.find('.');
    auto base = name.substr(0, dot);
    std::string_view ext = dot == std::string_view::npos ? std::string_view{} : name.substr(dot + 1);
    if (base.empty() || base.size() > 8 || ext.size() > 3) return false;
    if (ext.find('.') != std::string_view::npos) return false;
    if (dot != std::string_view::npos && ext.empty()) return false;
    for (char c : base) if (!isShortChar(c)) return false;
    for (char c : ext) if (!isShortChar(c)) return false;
    return true;
}

bool isValidLongName(std::string_view name) {
    if (name.empty() || name.size() > 255) return false;
    for (unsigned char c : name) {
        if (c < 0x20) return false;
        if (std::string_view("\\/:*?\"<>|").find(char(c)) != std::string_view::npos) return false;
    }
    return name.back() != '.' && name.back() != ' ';
}

bool ShortNameScope::reserve(std::string_view shortName) { return used_.insert(toUpperAscii(std::string(shortName))).second; }

std::string ShortNameScope::candidate(std::string_view longName, int n) const {
    std::string base, ext;
    auto dot = longName.rfind('.');
    std::string_view b = dot == std::string_view::npos || dot == 0 ? longName : longName.substr(0, dot);
    std::string_view e = dot == std::string_view::npos || dot == 0 ? std::string_view{} : longName.substr(dot + 1);
    for (char c : b) if (isShortChar(c) && c != '~') base += c;
    for (char c : e) if (isShortChar(c) && c != '~' && ext.size() < 3) ext += c;
    base = toUpperAscii(base);
    ext = toUpperAscii(ext);
    if (base.empty()) base = "FILE";
    std::string suffix = "~" + std::to_string(n);
    std::string cand = base.substr(0, 8 - suffix.size()) + suffix;
    if (!ext.empty()) cand += "." + ext;
    return cand;
}

std::string ShortNameScope::generate(std::string_view longName) {
    int& n = next_.try_emplace(candidate(longName, 1), 1).first->second;
    for (; n < 1000000; ++n) {
        auto cand = candidate(longName, n);
        if (used_.insert(cand).second) return cand;
    }
    return "KOMPOU~ZZ";
}

std::string ShortNameScope::preview(std::string_view longName) const {
    if (isValidShortName(longName) && !used_.count(toUpperAscii(std::string(longName)))) return std::string(longName);
    for (int n = 1; n < 1000000; ++n) {
        auto cand = candidate(longName, n);
        if (!used_.count(cand)) return cand + "|" + std::string(longName);
    }
    return "KOMPOU~ZZ|" + std::string(longName);
}

std::string ShortNameScope::makeFilename(std::string_view longName, std::string_view explicitShort) {
    if (!explicitShort.empty()) {
        reserve(explicitShort);
        if (iequals(explicitShort, longName)) return std::string(longName);
        return std::string(explicitShort) + "|" + std::string(longName);
    }
    if (isValidShortName(longName) && reserve(longName)) return std::string(longName);
    return generate(longName) + "|" + std::string(longName);
}

} // namespace kompou::msi
