// What `kompou import` takes from a .pkg that another tool built: pkgbuild and productbuild, or a program that writes the same
// format. pkg/Import.cpp makes the definition from it, as from a package of Kompou.
//
// Such a package can say more than a definition: a version, a folder and scripts for each component package, checks in
// JavaScript, bundles that the user may move. Nothing of it goes missing in silence: `notes` and the lists below tell what the
// definition does not have. The files are not read here.
#pragma once

#include "pkg/Languages.h"
#include "pkg/Read.h"

#include <map>
#include <string>
#include <utility>
#include <vector>

namespace kompou::pkg {

/// A choice or a component package that becomes a feature.
struct OtherFeature {
    std::string id, parent;
    std::string title, description;  // as in the Distribution, where they can be keys of the languages; "" for none
    bool hidden = false, selected = true, enabled = true;
    const ComponentFolder* package = nullptr;  // null for a group of features
    std::string identifier;                    // of the package; "" when it is none that a definition can give
    std::string root = "/";                    // the install-location of the package
    std::string version;                       // of the package, as it is there; the definition has OtherPackage::version for all
};

struct OtherPackage {
    std::string tool;  // its generator-version: "InstallCmds-883 (26C91)"
    std::string title, identifier, version;
    bool identifierMadeUp = false;
    std::string hostArchitectures;  // "x86_64,arm64"; "" when the package names none
    std::string scope;              // as product.scope; "" for the whole computer
    std::string minimumSystemVersion;
    std::vector<Language> languages;    // `name` is that of the folder: "English" of English.lproj
    std::vector<OtherFeature> features;  // each one after its parent
    std::vector<std::pair<const ComponentFolder*, std::string>> scripts;  // the packages with scripts, and a folder name for each
    std::vector<std::string> missing;   // the packages that the Distribution names and the file does not have
    bool hasChecks = false;             // the Distribution has JavaScript
    std::vector<std::string> notes;
};

/// Reads the Distribution and the PackageInfo of `p`, which has to outlive the result. `fileName`: that of the package without
/// its extension, for a package without a title. Throws std::runtime_error.
OtherPackage readOtherPackage(const PackageArchive& p, const std::string& fileName);

/// The texts of a Localizable.strings in any of its usual forms: UTF-8 or UTF-16, with comments and keys without quotes.
/// Throws std::runtime_error.
std::map<std::string, std::string> readAnyStringsFile(const std::string& bytes);

/// The absolute path of an install-location: "/Applications/" -> "/Applications", "" -> "/". Throws std::runtime_error for one
/// with "..".
std::string installRoot(const std::string& location);

} // namespace kompou::pkg
