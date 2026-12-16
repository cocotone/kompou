// The Bom (bill of materials, a "BOMStore" file) of a component package: every path of its Payload
// with type, mode, owner, size and checksum. macOS Installer reads it to know what the package
// installs and keeps it as the receipt (`pkgutil --files`, `lsbom`).
//
// Apple has not published the format. The layout follows what Apple's tools write, as read from a
// Bom made by them (the test data of the apple-bom crate, apple-platform-rs) and from that crate's
// description of the format; no code of other Bom writers is used. All numbers are big-endian.
//
//   header      "BOMStore", version 1, number of blocks, offsets and lengths of the block index
//               and the variables; padded to 512 bytes
//   blocks      the data blocks, one after the other from offset 512
//   variables   BomInfo, Paths, HLIndex, VIndex, Size64 (a block index each)
//   block index count, (offset, length) per block (block 0 is null), then an empty free list
//
// Paths is a tree ("tree", block size 4096) of 4096-byte nodes. A leaf lists (path info block,
// file block) pairs sorted by parent id and then name; a path info block holds the path id and the
// block of its record (type, mode, owner, time, size, checksum); a file block holds the parent id
// and the name. With more than one leaf, a root node lists (leaf, last file block of the leaf).
// The record of a symbolic link has its target, and the size and the checksum of that.
// HLIndex, VIndex and Size64 are empty trees (no hard links, no files of 4 GiB or more).
#pragma once

#include <cstdint>
#include <string>
#include <vector>

namespace kompou::pkg {

struct BomEntry {
    std::string path;  // "." (the install location) or "./dir/file"
    bool directory = false;
    uint32_t mode = 0;  // the full st_mode: S_IFDIR, S_IFREG or S_IFLNK with the permissions
    uint32_t uid = 0, gid = 0;
    uint32_t mtime = 0;
    uint64_t size = 0;    // files only; less than 4 GiB
    uint32_t cksum = 0;   // files only: PosixCksum of the content
    std::string link;     // a symbolic link: its target; size and cksum are those of the target then
};

/// The largest file a Bom record describes (its size field has 32 bits; Size64 is not written).
constexpr uint64_t kBomMaxFileSize = 0xFFFFFFFFull;

/// The Bom of `entries`. They must contain "." and every parent of every path, each once; their
/// order does not matter. Throws std::invalid_argument when they do not.
std::string writeBom(const std::vector<BomEntry>& entries);

/// Sorts payload paths so that every directory comes before what is inside it ("./a", "./a/b",
/// "./a b"): the order of the Payload's entries.
bool payloadPathLess(const std::string& a, const std::string& b);

} // namespace kompou::pkg
