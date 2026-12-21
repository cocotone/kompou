// Comparing two .pkg files: `kompou diff old.pkg new.pkg`, and the check of `kompou import`, whose rebuilt package must
// have no differences from the original.
//
// What is compared:
//   Distribution, PackageInfo   the XML, one element per line (attributes sorted, text trimmed), line by line
//   Resources/                  the pages of the installer: text line by line, other files by their bytes
//   Payload                     each path: the kind (file, folder, link), mode, owner, size, the content (SHA-1) or the target
//   Scripts                     each script line by line
//   the signature               whether the archive is signed, and the certificate of the signer
//   other files of the archive  by their bytes
// The times (the creation time of the archive and those in the Payload) and the Bom, which lists the Payload, are not
// compared: compare the bytes of the files to know that they are the same.
#pragma once

#include <cstddef>
#include <string>

namespace kompou::pkg {

struct PackageDiff {
    std::string text;    // what differs, in sections; empty when nothing does
    size_t changes = 0;  // the number of lines, entries and files that differ
};

/// Compares the packages. Throws std::runtime_error, naming the file, when one cannot be read.
PackageDiff diffPackages(const std::string& oldPath, const std::string& newPath);

/// The lines of `a` that are not in `b` ("  - ") and of `b` not in `a` ("  + "), in order, with `indent` before them;
/// "" when they are the same. `changes` counts the lines.
std::string diffLines(const std::string& a, const std::string& b, const std::string& indent, size_t& changes);

/// The XML `text` with one element per line, its attributes sorted, text trimmed; `text` itself when it is no XML.
std::string canonicalXml(const std::string& text);

} // namespace kompou::pkg
