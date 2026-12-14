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

} // namespace kompou::pkg
