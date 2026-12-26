// The identifiers of the component packages, under which macOS keeps the receipts: "<identifier>.<feature id in lowercase>",
// or the one that macos.pkg.packageIdentifiers gives. With the identifiers of the packages that another tool built, an
// upgrade, the removal of features and the uninstaller find what those installed.
//
// Only the package gets the other identifier. The choice of the feature keeps its id, which others use with
// `installer -applyChoiceChangesXML` (docs/macos.md#the-ids-of-the-choices).
#pragma once

#include "core/Diagnostics.h"
#include "ir/Model.h"

#include <string>

namespace kompou::pkg {

/// The identifier of the package of `feature`, one of `features` or of macos.pkg.previousFeatures.
std::string packageIdentifier(const ir::MacPkg& mac, const std::string& feature);

/// Whether macos.pkg.packageIdentifiers takes `id`: 1 to 200 letters, digits, spaces, ".", "_", "-" and "+", a letter or digit
/// first and no space at the end. Tools take nearly anything; these are safe in the file name of a receipt, in the scripts and
/// in the JavaScript of the Distribution.
bool isPackageIdentifier(const std::string& id);

/// Checks macos.pkg.packageIdentifiers: a bad entry (KOMPOU1721), and two packages with one identifier (KOMPOU1710).
void checkPackageIdentifiers(const ir::Package& pkg, Diagnostics& d);

} // namespace kompou::pkg
