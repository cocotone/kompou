// Comparing two .deb or two .rpm files, of Kompou or another tool: `kompou diff old.deb new.deb`.
//
// What is compared, in the order of the output:
//   the archive                 how the parts of the file are compressed, the names of those that dpkg does not read, such as a signature,
//                               and whether an .rpm is a source package
//   the signature of an .rpm    whether it has one; it is not checked, and the output does not say whose it is
//   control, header             the fields one by one, and the relations to other packages, the configuration files and the triggers
//                               as lists without an order; a text of several lines, such as the description, line by line
//   the scripts                 line by line; of an .rpm also the program that runs them, their flags (%pre -e) and priority
//   files                       each path: its kind, mode, owner and size, its content or the target of a link, whether it is another
//                               name of a file (a hard link); of an .rpm also its flags (config, ghost) and its capabilities
// What is not: the times, md5sums, the order in the archives, the numbers of devices, what is in the parts that dpkg does not read, and what the
// header of an .rpm says of its build (the host, the changelog, the source package; whether rpmbuild found a relation itself) or besides
// (translations, the languages of files, what `rpm -V` checks). So "no differences" does not mean the same bytes.
//
// The packages may come from anyone: what is read is limited (core/PackageDiff.h), and what is printed goes through printable().
#pragma once

#include "core/Diagnostics.h"
#include "core/PackageDiff.h"

#include <string>

namespace kompou::linuxpkg {

/// Compares two .deb files, or two .rpm files. Returns false, with KOMPOU6020 for the file, when one cannot be read.
bool diffPackages(const std::string& oldPath, const std::string& newPath, PackageDiff& diff, Diagnostics& d);

} // namespace kompou::linuxpkg
