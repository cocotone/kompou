// Writes a product archive (.pkg) from pkg::lower's result:
//
//   Distribution
//   Resources/<page files>
//   Resources/<language>.lproj/ those that differ between the languages, and Localizable.strings (pkg/Languages.h)
//   <Feature>.pkg/Bom           the paths of the Payload (pkg/Bom.h)
//   <Feature>.pkg/Payload       the files and folders: cpio (odc), gzip
//   <Feature>.pkg/Scripts       preinstall / postinstall: cpio (odc), gzip
//   <Feature>.pkg/PackageInfo
//
// The same definition, sources and time give the same bytes on Windows, macOS and Linux: entries
// are in a fixed order, owners are fixed (root:wheel), and every time in the archive is `time`.
#pragma once

#include "core/Diagnostics.h"
#include "pkg/Lower.h"

#include <cstdint>
#include <optional>
#include <string>

namespace kompou::pkg {

/// Writes `p` to `outPath`. Returns false (with KOMPOU4103) when a file cannot be read or the
/// package cannot be written; no partial package is left behind.
bool build(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d);

/// The time written into a package: SOURCE_DATE_EPOCH (seconds since 1970) when it is set, so that
/// builds can be reproduced, otherwise now. nullopt when SOURCE_DATE_EPOCH is not a number.
std::optional<int64_t> packageTime();

} // namespace kompou::pkg
