// The XML files of a product archive: PackageInfo of each component package and the Distribution
// of the product (installer-gui-script), as macOS Installer reads them.
//
// PackageInfo: install-location "/", relocatable="false" (files are not searched for elsewhere),
// overwrite-permissions="false" (folders that exist keep their permissions), auth "root" unless the
// package installs into the home folder only (product.scope perUser: auth "none").
//
// Distribution: the title, the pages (welcome, readme, license, conclusion, background; their files
// are in Resources/, or in Resources/<language>.lproj/ of a package with several languages, pkg/Languages.h), options (customize when there is more than one visible choice,
// hostArchitectures), domains from product.scope, the oldest macOS (volume-check), the choices with
// their outline, and a pkg-ref per component package ("#<file>.pkg").
//
// A choice that the user can change starts selected when its package is installed, if one of the product is, else as the
// feature says (start_selected="startSelected(true)", a function in <script>). The hidden choice with the files of a
// feature that has features below it is selected with any of those (selected="selectedWith([...])").
#pragma once

#include "pkg/Lower.h"

#include <string>

namespace kompou::pkg {

/// The PackageInfo of `c`; `numberOfFiles` counts its Payload entries.
std::string packageInfo(const Product& p, const ComponentPackage& c);

/// The Distribution of `p`.
std::string distribution(const Product& p);

} // namespace kompou::pkg
