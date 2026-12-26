// Reading a xar archive, the container of a .pkg (pkg/Xar.h writes it and describes the format), as Apple's tools and Kompou
// make it. The data of a file is stored as it is or compressed with zlib; other encodings (bzip2, lzma) are refused when
// the data is read. SHA-1 checksums, of the table of contents and of the data, are checked; others are not.
//
// The archive may come from anyone: XarReader.cpp limits what its table of contents can take up. A path is the names of the
// folders joined with "/", and no name is empty, "." or ".." or has a "/" or a zero byte. What Windows would take as a path or
// a device is left to who writes files (isPathBelow in core/Text.h).
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <unordered_map>
#include <vector>

namespace kompou::pkg {

struct XarEntry {
    std::string path;      // "Distribution", "Main.pkg/Payload"
    std::string type;      // file, directory, symlink, ...
    uint32_t mode = 0;     // permissions
    bool hasData = false;
    uint64_t offset = 0, length = 0, size = 0;  // the place in the heap, the stored and the extracted size
    std::string encoding;  // application/octet-stream, application/x-gzip (zlib), ...
    std::string checksumStyle, archivedChecksum, extractedChecksum;  // lower case
};

struct XarArchive {
    std::string path;           // the file on the disk
    uint64_t heapStart = 0, heapSize = 0;
    std::string creationTime;   // as written
    bool signature = false;     // a signed package; the signature is not checked
    std::vector<std::string> certificates;  // of the signature (DER), the signer's first
    std::vector<XarEntry> entries;          // in the order of the table, folders before what they hold; no path twice

    const XarEntry* find(const std::string& path) const;
    std::unordered_map<std::string, size_t> index;  // the place of a path in `entries`
};

/// Reads the header and the table of contents. Throws std::runtime_error when the file is not a xar archive, is damaged or is
/// beyond the limits.
XarArchive readXar(const std::string& path);

/// Passes the extracted data of `entry` to `sink` in pieces. There is no limit to its size but that the table says
/// (`entry.size`), which can be far more than the size of the archive. Throws std::runtime_error, for a wrong checksum after
/// the last piece.
void streamXarData(const XarArchive& archive, const XarEntry& entry, const std::function<void(const char* data, size_t size)>& sink);

/// The extracted data of `entry`. Throws std::runtime_error, also when it is larger than `limit` bytes.
std::string readXarData(const XarArchive& archive, const XarEntry& entry, uint64_t limit);

/// Seconds since 1970 of "2024-05-01T12:00:00", the inverse of isoTime (pkg/Xar.h); a "Z" or fractions after it are ignored.
std::optional<int64_t> parseIsoTime(const std::string& text);

} // namespace kompou::pkg
