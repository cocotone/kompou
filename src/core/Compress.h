// Deflate (RFC 1951) in its zlib (RFC 1950) and gzip (RFC 1952) wrappers, and CRC-32, through miniz.
// The macOS package writers use them: gzip for the Payload and Scripts of a .pkg, zlib for the table
// of contents of a xar archive and for the chunks of a compressed disk image (UDZO).
//
// The output depends only on the input and the level, never on the time or the machine, so that a
// package built twice has the same bytes (the gzip header carries no time and no file name).
#pragma once

#include <cstddef>
#include <cstdint>
#include <optional>
#include <string>

namespace kompou {

/// CRC-32 (IEEE 802.3, as zlib and gzip compute it). Pass the previous value to continue a running CRC.
uint32_t crc32(const void* data, size_t size, uint32_t crc = 0);
inline uint32_t crc32(const std::string& bytes, uint32_t crc = 0) { return crc32(bytes.data(), bytes.size(), crc); }

/// Compression levels 0 (stored) to 10 (miniz's best, slower than zlib's 9).
constexpr int kDefaultCompressionLevel = 9;

/// `bytes` deflated with a zlib header and an Adler-32 trailer.
std::string zlibCompress(const std::string& bytes, int level = kDefaultCompressionLevel);

/// `bytes` deflated in a gzip member with no time, no file name and the OS byte of Unix (3).
std::string gzipCompress(const std::string& bytes, int level = kDefaultCompressionLevel);

/// The data of a zlib stream; nullopt when it is not a valid one.
std::optional<std::string> zlibDecompress(const std::string& bytes);

/// The data of a single gzip member; nullopt when it is not a valid one (header, CRC-32 or size).
std::optional<std::string> gzipDecompress(const std::string& bytes);

} // namespace kompou
