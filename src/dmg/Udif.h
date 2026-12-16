// A compressed disk image (UDIF, the format of .dmg files, in its UDZO variant: zlib), made from the raw
// image of a volume (dmg/Hfs.h). Apple has not published the format; the layout follows what hdiutil
// writes, as Apple's tools and other readers (7-Zip, apple-dmg) read it. No code of other writers is used.
//
//   data fork   the chunks of the image, one after the other: each 512 sectors (256 KiB) of the raw image,
//               zlib-compressed, stored as they are when compressing does not make them smaller, or left
//               out when they are all zero (zero fill: the checksum counts them as zeros)
//   XML         a property list whose resource-fork/blkx entry describes the one partition (the whole
//               disk: there is no partition map, as with hdiutil -layout NONE) with a "mish" table: per
//               chunk its type, sectors, and offset and length in the data fork; plus an empty plst entry
//   koly        the 512-byte trailer: where the data fork and the XML are, the CRC-32 of the data fork,
//               the CRC-32 of the partitions' checksums (the master checksum), and the number of sectors
//
// All numbers are big-endian. The same raw image gives the same bytes: the segment id comes from the
// content, and nothing depends on the time.
#pragma once

#include "core/Diagnostics.h"

#include <cstdint>
#include <string>

namespace kompou::dmg {

/// The sectors of a chunk (and the buffers a reader needs for one, in the mish table).
constexpr uint32_t kUdifChunkSectors = 512;

/// Writes `rawPath` (a multiple of 512 bytes) as a UDZO image to `outPath`. KOMPOU4105 when a file cannot be
/// read or written.
bool writeUdzo(const std::string& rawPath, const std::string& outPath, Diagnostics& d);

} // namespace kompou::dmg
