// Which names of files a Mac takes as equal. A package says nothing about it, but the disk decides what it becomes: two files
// with equal names are one, and a symbolic link leads to a file with a name equal to its target.
//
// APFS, which every Mac starts from since macOS 10.13, finds a file by any spelling of the same characters ("é" as one code
// point or as "e" and an accent, が as one or as か and a mark). On a disk that is not case-sensitive, the default, upper
// and lower case are equal too. The tables come from tools/gen-mac-names.py.
#pragma once

#include <string>

namespace kompou::pkg {

/// A key of the name or path `utf8`: equal for names that every Mac takes as equal, whatever the disk.
std::u32string spellingKey(const std::string& utf8);

/// The same for a disk that is not case-sensitive.
std::u32string caseKey(const std::string& utf8);

} // namespace kompou::pkg
