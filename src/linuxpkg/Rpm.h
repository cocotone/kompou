// Writes an .rpm in the version 4 format (rpm.org, "RPM V4 Package format"; RHEL 8 and later, Fedora, openSUSE) from
// linuxpkg::lower's result, without rpmbuild:
//
//   lead        96 bytes that say what the file is
//   signature   the sizes, and the digests of the header (linuxpkg/RpmHeader.h)
//   header      everything about the package and its files, with the digest of the payload
//   payload     the files: cpio ("newc"), gzip
//
// The digests are SHA-256, with SHA-1 of the header as the id that rpm gives a package; there is no MD5, as in packages that
// rpmbuild makes where MD5 is switched off. The release is 1 without a linux.revision. The same definition, sources and time give the same bytes
// on Windows, macOS and Linux.
#pragma once

#include "core/Diagnostics.h"
#include "linuxpkg/Lower.h"

#include <cstdint>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

/// The largest file of a cpio archive in this format: 4 GiB - 1.
constexpr uint64_t kMaxRpmFileSize = 0xFFFFFFFFull;

/// Writes `p` to `outPath`. Returns false (with KOMPOU4203) when a file cannot be read or the package cannot be written; no
/// partial package is left behind.
bool buildRpm(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d);

/// What the .rpm has of `p`: not the folders that belong to the system, such as /usr/bin, which a package must not own.
std::vector<Item> rpmItems(const Product& p);

/// What the header says of the payload.
struct RpmPayload {
    uint64_t size = 0, archiveSize = 0;    // compressed, and not
    std::string digest, archiveDigest;     // SHA-256 of the two
    std::vector<std::string> fileDigests;  // of each item; "" for folders and links
};

/// The bytes of the header of `p` with the files `items` (rpmItems). `kompou import` compares it with that of a package.
std::string rpmHeader(const Product& p, const std::vector<Item>& items, const RpmPayload& payload, int64_t time);

/// What an .rpm of `p` that is not signed has before this header: the lead and the signature structure.
std::string rpmStart(const Product& p, const std::string& header, const RpmPayload& payload);

/// "x86_64", "aarch64" or "i686".
const char* rpmArchitecture(ir::Platform platform);

/// The processor in what a package provides, "example(x86-64)": "x86-64", "aarch-64" or "x86-32".
const char* rpmIsa(ir::Platform platform);

} // namespace kompou::linuxpkg
