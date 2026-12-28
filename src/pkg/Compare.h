// Comparing two .pkg files, of Kompou or another tool: `kompou diff old.pkg new.pkg`.
//
// What is compared, in the order of the output:
//   the signature               whether the archive is signed, and the certificate of the signer; it is not checked
//   Distribution, PackageInfo   the XML, one element per line (attributes sorted, text trimmed), line by line
//   Resources/                  text line by line, other files by their bytes
//   Payload, Scripts            each path: its kind, mode, owner and size, and its content (the target of a link); a script
//                               line by line
//   the other files of the archive, by their bytes
// What is not: the times, the Bom (the list of the Payload), and what the archive says of its own files and folders besides
// their names and data. So "no differences" does not mean the same bytes.
//
// The packages may come from anyone: what is read is limited as for `kompou import`, and what is printed goes through
// printable().
#pragma once

#include "core/Diagnostics.h"

#include <cstddef>
#include <string>

namespace kompou::pkg {

struct PackageDiff {
    std::string text;    // what differs, in sections; "no differences\n" when nothing does
    size_t changes = 0;  // the lines, paths and files that differ
};

/// Compares the packages. Returns false, with KOMPOU6020 for the file, when one cannot be read.
bool diffPackages(const std::string& oldPath, const std::string& newPath, PackageDiff& diff, Diagnostics& d);

} // namespace kompou::pkg
