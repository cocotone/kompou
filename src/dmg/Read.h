// Reading a disk image (.dmg): the inverse of dmg/Udif.h, dmg/Hfs.h and dmg/DsStore.h, for any UDIF image with one Mac OS
// Extended volume, as Kompou and hdiutil write it.
//
//   UDIF       the chunks of the partition with the volume: zeros, raw or zlib. Images compressed with bzip2, LZFSE or LZMA,
//              and encrypted ones, are refused. A chunk is decompressed when something in it is read: the size that an image
//              gives its volume costs neither memory nor disk space.
//   HFS+       the catalog: folders, and files with their data forks. APFS is refused.
//   .DS_Store  the Finder window of the root folder: the size of the window and of the icons.
//
// Everything here throws std::runtime_error when the image is damaged, of a kind that is not read or beyond the limits.
// Nothing is written to the disk, and the names are those of the image: who writes files checks them.
#pragma once

#include <cstdint>
#include <fstream>
#include <functional>
#include <string>
#include <utility>
#include <vector>

namespace kompou::dmg {

using Sink = std::function<void(const char* data, size_t size)>;

/// The raw volume of an image.
class ImageReader {
public:
    explicit ImageReader(const std::string& path);

    /// The size of the volume in bytes, as the image says.
    uint64_t size() const { return size_; }
    /// Passes `size` bytes from `offset` on to `sink` in pieces.
    void read(uint64_t offset, uint64_t size, const Sink& sink);
    /// The same as a string, for up to 64 MB.
    std::string read(uint64_t offset, uint64_t size);

private:
    struct Chunk {
        uint64_t start = 0, size = 0;     // in the volume, in bytes
        uint64_t offset = 0, length = 0;  // in the file
        bool zlib = false;
    };
    std::string fileAt(uint64_t offset, uint64_t size);
    void load(size_t chunk);

    std::string path_;
    std::ifstream in_;
    uint64_t fileSize_ = 0, size_ = 0;
    std::vector<Chunk> chunks_;  // in the order of the volume; what is in none of them is zeros
    size_t loaded_ = SIZE_MAX;   // the chunk in `data_`
    std::string data_;
};

// Names are as HFS+ stores them, decomposed (NFD): compare them through dmg::hfsName. A name is never empty, "." or "..".
struct VolumeFile {
    std::string path;  // from the root, "/" between names: "Synth.pkg", ".background/back.png"
    bool directory = false;
    bool link = false;  // a symbolic link: its data is the target
    uint32_t mode = 0;
    uint64_t size = 0;
    std::vector<std::pair<uint64_t, uint64_t>> extents;  // the first block and the number of blocks of each piece
    std::string refusal;  // why the data cannot be read; "" when it can
};

struct Volume {
    std::string name;
    uint32_t blockSize = 0;
    std::vector<VolumeFile> files;  // sorted by path, so a folder is before what it holds
};

/// The files of the volume, without those that HFS+ keeps for itself.
Volume readHfs(ImageReader& image);

/// Passes the data of `file` to `sink` in pieces, `file.size` bytes together.
void readFile(ImageReader& image, const Volume& volume, const VolumeFile& file, const Sink& sink);

/// 0 for what the .DS_Store does not say, or what no window has.
struct FinderSettings {
    int width = 0, height = 0;  // of the window's content, in points
    int iconSize = 0;
};

FinderSettings readDsStore(const std::string& bytes);

} // namespace kompou::dmg
