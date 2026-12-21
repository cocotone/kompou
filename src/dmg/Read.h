// Reading a disk image for `kompou import`: the volume of a UDIF image (.dmg) as Kompou and hdiutil write it, its files,
// and the Finder window of its .DS_Store. The inverse of dmg/Udif.h, dmg/Hfs.h and dmg/DsStore.h, for any image of one
// Mac OS Extended volume:
//
//   UDIF     the chunks of the partition with the HFS+ volume (zero fill, raw, zlib); an image with a partition map
//            (GUID, Apple) is read from its Apple_HFS partition. bzip2, LZFSE and LZMA chunks, and encrypted images, are
//            refused.
//   HFS+     the catalog B-tree: folders and files with their data forks (the extents in the catalog record; a file in more
//            than eight pieces is refused). APFS is refused.
//   .DS_Store  the records of the root folder: the size of the window (bwsp), the size of the icons and the picture (icvp).
//
// All of these throw std::runtime_error when the image is damaged or of a kind that is not read.
#pragma once

#include <cstdint>
#include <string>
#include <utility>
#include <vector>

namespace kompou::dmg {

/// Writes the raw volume of the image `dmgPath` to `rawPath`.
void readUdif(const std::string& dmgPath, const std::string& rawPath);

// Names are given as HFS+ stores them, decomposed (NFD): compare them through dmg::hfsName.
struct VolumeFile {
    std::string path;  // relative to the root, '/' between names: "Synth.pkg", ".background/back.png"
    bool directory = false;
    bool link = false;  // a symbolic link (its data is the target)
    uint32_t mode = 0;
    uint64_t size = 0;
    std::vector<std::pair<uint64_t, uint64_t>> extents;  // start block and block count of the data
};

struct Volume {
    std::string name;
    uint32_t blockSize = 0;
    std::vector<VolumeFile> files;  // folders before what they hold
};

/// The files of the HFS+ volume in the raw image `rawPath`.
Volume readHfs(const std::string& rawPath);

/// Copies the data of `file` from the raw image to `outPath`.
void extractFile(const std::string& rawPath, const Volume& volume, const VolumeFile& file, const std::string& outPath);

/// What the .DS_Store of the root folder says of the Finder window; 0 for what it does not say.
struct FinderSettings {
    int width = 0, height = 0;  // the size of the window's content in points
    int iconSize = 0;
};

FinderSettings readDsStore(const std::string& bytes);

} // namespace kompou::dmg
