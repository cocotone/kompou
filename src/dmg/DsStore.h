// The Finder window of the disk image: the .DS_Store file at the root of the volume, with the window's
// size, the icon view (icon size, background picture) and where each icon is. Apple has not published the
// format; the layout follows the public descriptions of the format (the "Bud1" buddy allocator and the
// "DSDB" B-tree) and what the Finder writes. No code of other writers is used.
//
//   .DS_Store   4 bytes (1), the Bud1 header (where the allocator's info block is), then blocks whose sizes
//               are powers of two: the info block (the addresses of the blocks, the "DSDB" directory entry
//               and the free lists), the DSDB block (root node, levels, records, nodes, page size) and one
//               leaf node with the records, sorted by file name (without case) and record type
//   records     ".": bwsp (window: a binary property list), icvp (icon view: a binary property list with
//               the alias of the background picture), icvl, vSrn; each icon: Iloc (its position)
//   alias       the background picture as a classic alias record (version 2): the volume (name, creation
//               date), the folder and file ids (catalog node ids of dmg/Hfs.h), and the names and paths
//
// All numbers are big-endian.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kompou::dmg {

/// A file of the volume as an alias record names it.
struct AliasTarget {
    std::string volumeName;
    uint32_t volumeCreated = 0;  // HFS+ time (hfsTime) of the volume header
    std::string path;            // in the volume, '/' between names: ".background/back.png"
    uint32_t fileId = 0, parentId = 0;  // catalog node ids
    uint32_t created = 0;        // HFS+ time of the file
};

/// The alias record (Alias Manager, version 2) of a file on the volume.
std::string aliasRecord(const AliasTarget& target);

struct FinderIcon {
    std::string name;  // a file or folder at the root of the volume
    int x = 0, y = 0;  // the middle of the icon, in points from the top left of the window's content
};

struct FinderWindow {
    int left = 200, top = 120;          // the window's position on the screen
    int width = 640, height = 400;      // the size of its content, in points
    int iconSize = 128;
    int textSize = 12;
    std::vector<FinderIcon> icons;
    std::string backgroundAlias;        // aliasRecord of the picture; empty: no picture
};

/// The .DS_Store of the root folder.
std::string dsStore(const FinderWindow& window);

/// A binary property list ("bplist00") of a dictionary, for the records of a .DS_Store.
struct PlistValue {
    enum class Type { Bool, Int, Real, String, Data } type = Type::Int;
    bool b = false;
    int64_t i = 0;
    double r = 0;
    std::string s;  // String (UTF-8) or Data
};
std::string binaryPlist(const std::vector<std::pair<std::string, PlistValue>>& dict);

/// The width and height in pixels of a PNG picture, or {0, 0} when `bytes` is not one.
std::pair<int, int> pngSize(const std::string& bytes);

} // namespace kompou::dmg
