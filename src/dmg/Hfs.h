// An HFS+ volume (Apple's Technical Note TN1150, "HFS Plus Volume Format"), written as a raw image for the
// disk image of `--target dmg` (dmg/Udif.h compresses it). Written from the specification; no code of other
// HFS+ writers is used.
//
// The volume is HFSX (signature "HX", version 5) with the binary key comparison: names are compared as
// sequences of UTF-16 code units, so the order of the catalog needs no case-folding table. macOS mounts it
// as "Mac OS Extended (Case-sensitive)". Names are stored decomposed (TN1150, Unicode Subtleties).
//
//   block 0           the boot blocks (zero) and the volume header at byte 1024
//   allocation file   one bit per allocation block (4096 bytes), most significant bit first
//   extents file      a B-tree with no records: every file is one extent
//   catalog file      a B-tree of 4096-byte nodes: a folder or file record and a thread record per item
//   file data         each file in one run of blocks, in catalog order
//   free blocks
//   last block        the alternate volume header, 1024 bytes before the end
//
// There is no journal, no attributes file and no resource fork. Owners are 99:99 ("unknown": macOS shows
// the user who mounted the image), and every date is the time of the build, so the same input gives the
// same bytes. All numbers are big-endian.
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kompou::dmg {

/// The catalog node id of the root folder of a volume.
constexpr uint32_t kHfsRootFolderId = 2;
/// The size of an allocation block.
constexpr uint32_t kHfsBlockSize = 4096;
/// The longest name (in UTF-16 code units, decomposed).
constexpr size_t kHfsMaxName = 255;

struct HfsItem {
    std::string path;        // relative to the root, '/' between names: "Synth.pkg", ".background/back.png"
    bool directory = false;
    uint32_t mode = 0;       // permissions: 0755, 0644
    std::string source;      // a file: the file on the build machine, or
    std::string data;        //   its content, when source is empty
    bool hidden = false;     // the Finder's invisible flag
};

struct HfsVolume {
    std::string name;
    int64_t time = 0;              // seconds since 1970: every date of the volume
    std::vector<HfsItem> items;    // any order; the folders of every path are listed
    bool openWindow = true;        // the Finder opens the window of the root folder when the volume is mounted
};

/// A name as HFS+ stores it: UTF-16, decomposed, with ':' as '/' (the Finder's and the POSIX separators are
/// swapped on HFS+). Bytes that are not UTF-8 become U+FFFD.
std::u16string hfsName(const std::string& utf8);

/// Seconds since 1904-01-01 (HFS+ dates) of a time in seconds since 1970.
uint32_t hfsTime(int64_t unixTime);

/// The catalog node ids of the items (16, 17, ... in the order of their paths, a folder before what it
/// holds), as writeHfs gives them. Throws std::invalid_argument when a folder of a path is not listed,
/// a path is listed twice or a name is empty or too long (the caller checks names first: KOMPOU4106).
std::map<std::string, uint32_t> hfsCatalogIds(const HfsVolume& volume);

/// Writes the raw image of the volume to `outPath`. Returns false with KOMPOU4105 when a source cannot be
/// read or the image cannot be written.
bool writeHfs(const HfsVolume& volume, const std::string& outPath, Diagnostics& d);

} // namespace kompou::dmg
