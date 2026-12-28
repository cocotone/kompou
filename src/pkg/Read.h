// Reading a .pkg: a product archive (Distribution, Resources/ and a folder per component package, as productbuild and Kompou
// write it) or a single component package (PackageInfo, Bom, Payload and Scripts at the top, as pkgbuild writes it).
//
// The Payload and Scripts are cpio archives (core/CpioReader.h), compressed with gzip or not. Apple's own packages, and those
// of `pkgbuild --compression latest`, compress the Payload with pbzx (LZMA), which is refused.
//
// Nothing is written to the disk here, and the names are those of the package: who writes files checks them.
#pragma once

#include "core/CpioReader.h"
#include "pkg/XarReader.h"

#include <string>
#include <utility>
#include <vector>

namespace kompou::pkg {

struct ComponentFolder {
    std::string name;         // "Main.pkg"; "" for a component package alone
    std::string packageInfo;  // the XML of PackageInfo
    const XarEntry* payload = nullptr;  // in PackageArchive::xar
    const XarEntry* scripts = nullptr;
    const XarEntry* bom = nullptr;
};

struct PackageArchive {
    XarArchive xar;
    bool productArchive = true;  // false: a component package alone
    std::string distribution;    // the XML of Distribution; "" for a component package
    std::vector<std::pair<std::string, std::string>> resources;  // the files below Resources/: the path below it, the bytes
    std::vector<ComponentFolder> components;  // in the order of the archive

    PackageArchive() = default;
    PackageArchive(PackageArchive&&) = default;  // a copy would point into the entries of the original
    PackageArchive& operator=(PackageArchive&&) = default;
};

/// Reads the table of the archive, Distribution, Resources/ and each PackageInfo: up to 256 MB together. Throws
/// std::runtime_error.
PackageArchive readPackage(const std::string& path);

/// Reads the cpio archive in `entry` (a Payload or Scripts) as CpioReader does. Throws std::runtime_error, with the path of
/// the entry. The data can be far more than the package: the callbacks stop at a limit of their own.
void readArchived(const XarArchive& xar, const XarEntry& entry, const CpioReader::OnEntry& onEntry, const CpioReader::OnData& onData,
                  const CpioReader::OnEnd& onEnd);

struct ArchivedFile {
    CpioEntry entry;
    std::string data;  // the content of a file, the target of a link
};

/// Every item of a small cpio archive (Scripts, up to 64 MB) with its content. Throws std::runtime_error.
std::vector<ArchivedFile> readArchivedFiles(const XarArchive& xar, const XarEntry& entry);

} // namespace kompou::pkg
