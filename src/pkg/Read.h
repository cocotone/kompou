// Reading a .pkg for `kompou import` and `kompou diff`: a product archive (Distribution, Resources/ and a folder per
// component package, as productbuild and Kompou write it) or a single component package (PackageInfo, Bom, Payload and
// Scripts at the top, as pkgbuild writes it).
//
// The Payload and Scripts are cpio archives (pkg/Cpio.h), compressed with gzip or not. Apple's own packages, and those of
// `pkgbuild --compression latest --min-os-version ...`, compress the Payload with pbzx (LZMA), which is refused here.
#pragma once

#include "pkg/Cpio.h"
#include "pkg/Xar.h"

#include <functional>
#include <string>
#include <vector>

namespace kompou::pkg {

struct ComponentFolder {
    std::string name;              // "Main.pkg"; "" for the component package of a package that is no product archive
    std::string packageInfo;       // the XML of PackageInfo
    const XarEntry* payload = nullptr;
    const XarEntry* scripts = nullptr;
    const XarEntry* bom = nullptr;
};

struct PackageArchive {
    XarArchive xar;
    bool productArchive = true;    // false: a component package alone
    std::string distribution;      // the XML of Distribution ("" for a component package)
    std::vector<std::pair<std::string, std::string>> resources;  // the files below Resources/: path below it -> bytes
    std::vector<ComponentFolder> components;  // in the order of the archive
};

/// Reads the archive and its small files (Distribution, PackageInfo, Resources). Throws std::runtime_error.
PackageArchive readPackage(const std::string& path);

/// One file of a Payload or Scripts archive.
struct ArchivedFile {
    CpioEntry entry;
    std::string data;  // the content of a small file, or the target of a link
};

/// Reads the cpio archive in `entry` (a Payload or Scripts), and gives each item to `onEntry`, then its data to `onData`
/// in pieces, then calls `onEnd`. Throws std::runtime_error.
void readArchived(const XarArchive& xar, const XarEntry& entry, const CpioReader::OnEntry& onEntry, const CpioReader::OnData& onData,
                  const CpioReader::OnEnd& onEnd);

/// Every item of a small cpio archive (Scripts) with its content. Throws std::runtime_error.
std::vector<ArchivedFile> readArchivedFiles(const XarArchive& xar, const XarEntry& entry);

} // namespace kompou::pkg
