// Deflate (RFC 1951) in its zlib (RFC 1950) and gzip (RFC 1952) wrappers, and CRC-32, through miniz.
// The macOS package writers use them: gzip for the Payload and Scripts of a .pkg, zlib for the table
// of contents of a xar archive and for the chunks of a compressed disk image (UDZO); `kompou import` and
// `kompou diff` read them back.
//
// The output depends only on the input and the level, never on the time or the machine, so that a
// package built twice has the same bytes (the gzip header carries no time and no file name).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>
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

/// A gzip member written in pieces, for data larger than memory (the Payload of a .pkg). The bytes
/// are the same as gzipCompress of all the pieces at once, however the data is split.
class GzipWriter {
public:
    using Sink = std::function<void(const char* data, size_t size)>;
    explicit GzipWriter(Sink sink, int level = kDefaultCompressionLevel);
    ~GzipWriter();
    GzipWriter(const GzipWriter&) = delete;
    GzipWriter& operator=(const GzipWriter&) = delete;

    void write(const void* data, size_t size);
    void write(const std::string& bytes) { write(bytes.data(), bytes.size()); }
    /// Writes the rest of the deflate data and the trailer. Nothing can be written afterwards.
    void finish();
    /// Bytes given to write() so far.
    uint64_t size() const { return size_; }

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
    uint32_t crc_ = 0;
    uint64_t size_ = 0;
    bool finished_ = false;
};

/// Decompresses data that arrives in pieces (the Payload of a .pkg, the chunks of a disk image): raw deflate, a zlib
/// stream or a gzip member. Each write() passes on the data that it could decompress. Throws std::runtime_error when the
/// data is not valid: on write(), or on finish() when it ends early or the checksum or size of the trailer does not match.
/// Bytes after the end of the stream are ignored (`trailing()` counts them).
class Inflater {
public:
    enum class Format { Raw, Zlib, Gzip };
    using Sink = std::function<void(const char* data, size_t size)>;
    Inflater(Format format, Sink sink);
    ~Inflater();
    Inflater(const Inflater&) = delete;
    Inflater& operator=(const Inflater&) = delete;

    void write(const void* data, size_t size);
    void finish();
    /// Whether the end of the stream (and the gzip trailer) has been read.
    bool done() const;
    uint64_t trailing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

/// The data of a zlib stream; nullopt when it is not a valid one.
std::optional<std::string> zlibDecompress(const std::string& bytes);

/// The data of a single gzip member; nullopt when it is not a valid one (header, CRC-32 or size).
std::optional<std::string> gzipDecompress(const std::string& bytes);

} // namespace kompou
