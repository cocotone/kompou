// The uninstaller of a macOS package: a second .pkg without files, whose script removes what the packages
// of the product installed (docs/macos.md#uninstalling). macOS itself does not uninstall a .pkg.
//
// The script reads the receipts on the Mac it runs on, not the list of files of this build, so it removes
// another release and an installation with some of the features just as well:
//
//   1. stop the launchd jobs among the files (LaunchDaemons, LaunchAgents)
//   2. run macos.pkg.uninstaller.script, when there is one
//   3. delete the files in the receipts of the product that no other receipt has
//   4. delete the folders of those receipts that are empty now and that no other receipt has, except the folders of macOS
//   5. forget the receipts
//
// When a step fails, the script stops with an error and the receipts stay, so that it can run again.
// A package without a payload leaves no receipt, so nothing of the uninstaller itself stays.
//
// The package itself has the same script for each feature that only earlier releases had (macos.pkg.previousFeatures), and
// for each one that the user can clear in an upgrade. A step that fails does not make the installation fail there. The
// features of earlier releases are removed after the new files are installed, which stay; a cleared one before, so that its
// script need not know which of the other features, which can have some of its files, are selected.
#pragma once

#include "ir/Model.h"
#include "pkg/Lower.h"

#include <string>
#include <vector>

namespace kompou::pkg {

/// The uninstaller of `product` (the result of pkg::lower for `pkg`), as a product of its own for pkg::build. It has no
/// packages when there is nothing to uninstall: no package of `product` has files and there are no previousFeatures.
Product uninstaller(const ir::Package& pkg, const Product& product);

/// The shell script that removes the packages `identifiers`. `sharedFolders` (relative to the target, "Library/Fonts")
/// are never deleted; `hook`: run the script "uninstall" next to it first; `either`: fail when they are not at the destination but
/// in the other domain (for the computer, or in the home folder).
std::string uninstallScript(const std::vector<std::string>& identifiers, const std::vector<std::string>& sharedFolders, bool hook,
                            bool either = false);

/// The postinstall of `product` that removes `previous`, the package of a feature of an earlier release. It keeps what the
/// packages of `product` have, so the payloads must be the final ones: signing adds files to a bundle.
std::string previousScript(const Product& product, const std::string& previous);

/// The preinstall of `product` that removes `package`, a feature that the user cleared.
std::string leftOutScript(const Product& product, const std::string& package);

/// The folders that an uninstaller never deletes, relative to the target: those of macOS that products share, the ones
/// of `installLocations`, and the folders above them.
std::vector<std::string> sharedFolders(const std::vector<std::pair<std::string, std::string>>& installLocations);

} // namespace kompou::pkg
