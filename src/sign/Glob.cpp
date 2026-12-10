#include "sign/Glob.h"

#include "core/Text.h"

#include <vector>

namespace kompou::sign {

namespace {

std::vector<std::string> segments(std::string s) {
    s = toLowerAscii(replaceAll(s, "\\", "/"));
    std::vector<std::string> out;
    for (auto& part : split(s, '/'))
        if (!part.empty() && part != ".") out.push_back(part);
    return out;
}

/// One segment against one pattern segment with * and ?.
bool matchSegment(const std::string& p, size_t pi, const std::string& s, size_t si) {
    while (pi < p.size()) {
        if (p[pi] == '*') {
            for (size_t k = si; k <= s.size(); ++k)
                if (matchSegment(p, pi + 1, s, k)) return true;
            return false;
        }
        if (si >= s.size() || (p[pi] != '?' && p[pi] != s[si])) return false;
        ++pi;
        ++si;
    }
    return si == s.size();
}

bool matchSegments(const std::vector<std::string>& p, size_t pi, const std::vector<std::string>& s, size_t si) {
    if (pi == p.size()) return si == s.size();
    if (p[pi] == "**") {
        for (size_t k = si; k <= s.size(); ++k)
            if (matchSegments(p, pi + 1, s, k)) return true;
        return false;
    }
    return si < s.size() && matchSegment(p[pi], 0, s[si], 0) && matchSegments(p, pi + 1, s, si + 1);
}

} // namespace

bool globMatch(const std::string& pattern, const std::string& path) {
    auto p = segments(pattern);
    auto s = segments(path);
    if (p.empty() || s.empty()) return false;
    if (pattern.find('/') == std::string::npos && pattern.find('\\') == std::string::npos)
        return matchSegment(p[0], 0, s.back(), 0);
    return matchSegments(p, 0, s, 0);
}

} // namespace kompou::sign
