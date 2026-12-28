// Decompressing data that arrives in pieces, for the readers of .pkg and .dmg files: the Payload of a package (gzip), the
// files of a xar archive and the chunks of a disk image (zlib). core/Compress has the writers, and functions for data that
// is in memory at once.
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <memory>

namespace kompou {

/// A zlib stream or a gzip member. Each write() passes on the data that it could decompress, in pieces of up to 32 KB: the
/// caller stops at its own limit, by an exception from `sink`. Throws std::runtime_error when the data is not valid: on
/// write(), or on finish() when it ends early. The checksum is checked. Bytes after the end are counted, not read.
class Inflater {
public:
    enum class Format { Zlib, Gzip };
    using Sink = std::function<void(const char* data, size_t size)>;
    Inflater(Format format, Sink sink);
    ~Inflater();
    Inflater(const Inflater&) = delete;
    Inflater& operator=(const Inflater&) = delete;

    void write(const void* data, size_t size);
    void finish() const;
    /// The bytes after the end of the data.
    uint64_t trailing() const;

private:
    struct Impl;
    std::unique_ptr<Impl> impl_;
};

} // namespace kompou
