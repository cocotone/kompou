// Reading the languages of a .pkg back (pkg/Languages.h writes them): the texts of a Localizable.strings, and the cultures
// that the names of the .lproj folders stand for.
#pragma once

#include <map>
#include <string>
#include <vector>

namespace kompou::pkg {

/// The texts of a Localizable.strings that stringsFile wrote, by their keys. Throws std::runtime_error for any other one.
std::map<std::string, std::string> readStringsFile(const std::string& text);

/// A culture for each .lproj of a package, in their order, that languageName gives these names. A name has no region ("en"), so
/// it is the usual one ("en-US"), or another when the package has that one too. Throws std::runtime_error for a name that no
/// culture gives.
std::vector<std::string> culturesOf(const std::vector<std::string>& names);

} // namespace kompou::pkg
