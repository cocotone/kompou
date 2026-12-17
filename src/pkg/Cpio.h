// The cpio archive of a .pkg's Payload and Scripts, in the portable "odc" format (POSIX.1 cpio,
// magic 070707) that macOS Installer reads, gzip-compressed by the caller.
//
// Each entry gets a number of its own (1, 2, 3, ... in the order written), so that no two entries look like hard links of
// each other: the lower 16 bits are its inode number, the rest its device number, as pkgbuild writes them. The output depends only on what is
// written, never on the time or the machine.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace kompou::pkg {

class CpioWriter {
public:
    using Sink = std::function<void(const char* data, size_t size)>;
    /// The largest file an odc header can describe (11 octal digits): 8 GiB - 1.
    static constexpr uint64_t kMaxFileSize = 077777777777ull;

    explicit CpioWriter(Sink sink) : sink_(std::move(sink)) {}

    /// A directory. `mode` is the full st_mode (S_IFDIR | permissions).
    void directory(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime);
    /// The header of a file of `size` bytes; the data follows through data(), `size` bytes in all.
    /// `mode` is the full st_mode (S_IFREG | permissions).
    void fileHeader(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime, uint64_t size);
    void data(const char* bytes, size_t size);
    /// A whole file.
    void file(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime, const std::string& bytes);
    /// A symbolic link to `target`. `mode` is the full st_mode (S_IFLNK | permissions).
    void link(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime, const std::string& target) {
        file(path, mode, uid, gid, mtime, target);  // its data is the target
    }
    /// The TRAILER!!! entry that ends the archive.
    void finish();

    /// Bytes written so far.
    uint64_t size() const { return written_; }

private:
    void header(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t nlink, uint32_t mtime, uint64_t size);
    void put(const char* bytes, size_t size);

    Sink sink_;
    uint32_t next_ = 1;
    uint64_t written_ = 0;
    uint64_t pending_ = 0;  // data still owed to the last fileHeader
};

/// The CRC of POSIX `cksum` (polynomial 0x04C11DB7, the length appended, complemented): the checksum
/// a Bom records for each file. It is not the CRC-32 of zlib and gzip.
class PosixCksum {
public:
    void update(const void* data, size_t size);
    void update(const std::string& bytes) { update(bytes.data(), bytes.size()); }
    uint32_t value() const;

private:
    uint32_t crc_ = 0;
    uint64_t length_ = 0;
};

} // namespace kompou::pkg
