// The xar archive of a flat .pkg: a 28-byte header, the table of contents (TOC, XML compressed with
// zlib) and the heap with the data of the files.
//
//   header  "xar!", header size 28, version 1, compressed and uncompressed size of the TOC,
//           checksum algorithm 1 (SHA-1); big-endian
//   TOC     <xar><toc> with the creation time, the checksum of the TOC (heap offset 0, 20 bytes)
//           and a <file> per file and directory; directories hold their files
//   heap    the SHA-1 of the compressed TOC, then the data of each file in the order of its id
//
// A file's data is stored as it is ("application/octet-stream": the Payload and Scripts, already
// gzip-compressed) or compressed with zlib ("application/x-gzip", which is what xar calls zlib).
// Each carries the SHA-1 of the stored and of the extracted bytes.
//
// Signing (phase 4) adds a <signature> to the TOC and its bytes to the heap after the TOC checksum;
// the signing tool rewrites the archive for that, so nothing is reserved here.
#pragma once

#include <cstdint>
#include <functional>
#include <optional>
#include <string>
#include <vector>

namespace kompou::pkg {

struct XarFile {
    std::string path;        // "Distribution", "Main.pkg/Payload": directories are made for the parts
    std::string data;        // the content, unless `source` is given
    std::string source;      // a file on disk whose bytes are stored as they are
    bool compress = true;    // zlib (only for `data`)
    uint32_t mode = 0644;    // permissions
};

/// Writes the archive to `outPath`. Files and directories appear in the TOC in the order of
/// `files` (a directory where its first file is). `time` (seconds since 1970, UTC) is the
/// creation time and the time of every file. Throws std::runtime_error when a file cannot be read
/// or the output cannot be written.
void writeXar(const std::vector<XarFile>& files, const std::string& outPath, int64_t time);

/// "2024-05-01T12:00:00" for seconds since 1970 (UTC).
std::string isoTime(int64_t seconds);

/// Seconds since 1970 of "2024-05-01T12:00:00" (a "Z" or fractions after it are ignored); nullopt when it is none.
std::optional<int64_t> parseIsoTime(const std::string& text);

// Reading (`kompou import`, `kompou diff`): any xar archive, as Apple's tools and Kompou write it. The data of a file
// is stored as it is or compressed with zlib; other encodings (bzip2, lzma) are refused when the data is read. The
// checksums of the table of contents and of the data are checked when they are SHA-1, the only kind Apple's tools write.

struct XarEntry {
    std::string path;      // "Distribution", "Main.pkg/Payload"
    std::string type;      // file | directory | symlink | ...
    uint32_t mode = 0;     // permissions from the TOC
    bool hasData = false;
    uint64_t offset = 0, length = 0, size = 0;  // in the heap; stored and extracted size
    std::string encoding;  // the style of <encoding>: application/octet-stream, application/x-gzip (zlib), ...
    std::string archivedChecksum, extractedChecksum, checksumStyle;  // hex
    std::string linkTarget;
};

struct XarArchive {
    std::string path;           // the file on disk
    uint64_t heapStart = 0;     // byte offset of the heap
    std::string toc;            // the table of contents (XML)
    std::string creationTime;   // <creation-time>, as written
    bool signature = false;     // <signature> or <x-signature>: a signed package
    std::vector<std::string> certificates;  // the DER certificates of the signature, first the signer's
    std::vector<XarEntry> entries;          // in the order of the TOC, directories before what they hold

    const XarEntry* find(const std::string& path) const;
};

/// Reads the header and the table of contents of `path`. Throws std::runtime_error when it is not a xar archive or
/// is damaged.
XarArchive readXar(const std::string& path);

/// The extracted data of `entry`, which must not be larger than `limit` bytes. Throws std::runtime_error.
std::string readXarData(const XarArchive& archive, const XarEntry& entry, uint64_t limit = uint64_t(256) << 20);

/// Passes the extracted data of `entry` to `sink` in pieces. Throws std::runtime_error.
void streamXarData(const XarArchive& archive, const XarEntry& entry, const std::function<void(const char*, size_t)>& sink);

} // namespace kompou::pkg
