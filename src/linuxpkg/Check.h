// What a Linux package (`--target deb`, `--target rpm`) can install, checked before anything is written: the `linux` section, where each
// directory goes, and the declarations that only Windows Installer knows. As for macOS (pkg/Check.h), a declaration that
// has no meaning on Linux is an error, never left out silently.
//
// Codes: KOMPOU1800-1899 (docs/diagnostics.md); the rules shared with the .msi keep their codes.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <cstdint>
#include <map>
#include <optional>
#include <string>

namespace kompou::linuxpkg {

struct Layout {
    /// Directory id (yours, or a Linux folder) -> absolute path.
    std::map<std::string, std::string> paths;
    size_t components = 0;
    size_t files = 0;
};

/// Checks `pkg` for a Linux target ("deb" or "rpm", named in the messages). Returns false when there are errors.
bool check(const ir::Package& pkg, const std::string& target, Layout& out, Diagnostics& d);

/// An absolute path without empty, "." or ".." parts, control characters or a "/" at the end.
bool isInstallPath(const std::string& path);

/// A name that dpkg and rpm both take: lowercase letters, digits, "+", "-" and ".", two or more, a letter or digit first.
bool isPackageName(const std::string& name);

/// Who users can write to, "Name <address>", as dpkg and rpm have it.
bool isMaintainer(const std::string& s);

/// A version that dpkg and rpm both take without a revision: a digit first, then letters, digits, ".", "+" and "~".
bool isVersion(const std::string& version);

/// What stands behind the version, a revision of Debian or a release of rpm: letters, digits, ".", "+" and "~", and for `target` "rpm"
/// also "_" and "^".
bool isRevision(const std::string& revision, const std::string& target);

/// The largest epoch that dpkg takes (rpm: twice as much).
constexpr int64_t kMaxEpoch = 0x7FFFFFFF;

/// Permissions as three or four octal digits: "0600", "755".
std::optional<uint32_t> parseMode(const std::string& mode);

/// A relation of a .deb: "name", "name (>= 1.2)", "name:any", or several of them separated by "|".
bool isDebRelation(const std::string& relation);

/// A relation of an .rpm: `name` alone, or with `compare` ("<", "<=", "=", ">=", ">") and `version`.
struct RpmRelation {
    std::string name, compare, version;
};

/// Reads "name", "name >= 1.2-3", "/usr/bin/python3", "libfoo.so.1()(64bit)", or an expression in parentheses, "(a or b)", which is
/// the name as a whole. nullopt when it is none of them.
std::optional<RpmRelation> parseRpmRelation(const std::string& relation);

} // namespace kompou::linuxpkg
