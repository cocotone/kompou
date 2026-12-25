// A macOS package in several languages (macos.pkg.cultures). Installer takes the first language of the user that the
// package has, else English, else one of the others (not the first one: seen on macOS 26), from the folders
// Resources/<language>.lproj:
//
//   Localizable.strings    the title, the titles and descriptions of the choices, and the messages of the scripts
//   welcome.rtfd, ...      the pages and pictures that differ between the cultures, under one name in every language
//
// What is the same in every culture stays in Resources/ itself. The definition is read once per culture (ir::Translation).
// Only what Installer shows can differ: a package has its files once, so a loc() text that changes what is installed is an
// error (KOMPOU1718).
//
// The key of a text is the text in the first culture, so the Distribution can be read, and says the same as that of a package
// in this culture alone.
#pragma once

#include "core/Diagnostics.h"
#include "ir/Localization.h"
#include "pkg/Lower.h"

#include <map>
#include <string>
#include <vector>

namespace kompou::pkg {

/// Adds the languages of `others` to `p`, the result of pkg::lower for `pkg`; `uses` are the loc() texts of `pkg`.
void localize(Product& p, const ir::Package& pkg, const std::vector<ir::LocUse>& uses, const std::vector<ir::Translation>& others,
              Diagnostics& d);

/// The .lproj of a culture: its language, with the script where macOS has it ("ja", "zh-Hans", "sr-Latn"), or, when one of
/// `taken` has that already, the culture itself ("en-GB" after "en").
std::string languageName(const std::string& culture, const std::vector<Language>& taken);

/// The other way: a culture for each .lproj of a package, in their order, that languageName gives these names. A name has no
/// region ("en"), so it is the usual one ("en-US"), or another when the package has that one too. Throws std::runtime_error
/// for a name that no culture gives.
std::vector<std::string> culturesOf(const std::vector<std::string>& names);

/// The text of a Localizable.strings.
std::string stringsFile(const Language& language);

/// The texts of a Localizable.strings that stringsFile wrote. Throws std::runtime_error.
std::map<std::string, std::string> readStringsFile(const std::string& text);

} // namespace kompou::pkg
