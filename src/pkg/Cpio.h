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

/// An entry of a cpio archive that CpioReader reads.
struct CpioEntry {
    std::string path;      // as stored: "./Library/Fonts/a.ttf", "."
    uint32_t mode = 0;     // full st_mode
    uint32_t uid = 0, gid = 0, nlink = 0;
    uint64_t mtime = 0, size = 0;
    uint64_t dev = 0, ino = 0;
    bool isDirectory() const { return (mode & 0170000) == 0040000; }
    bool isLink() const { return (mode & 0170000) == 0120000; }
    bool isFile() const { return (mode & 0170000) == 0100000; }
};

/// Reads a cpio archive that arrives in pieces: the "odc" format (070707) that Kompou and pkgbuild write, and the
/// "newc" format (070701, 070702) of other tools. For each entry, `onEntry` gets its header, `onData` its data (a symbolic
/// link's data is its target), and `onEnd` is called when the entry is complete. Throws std::runtime_error when the
/// archive is damaged; finish() throws when it ends before the TRAILER!!! entry.
class CpioReader {
public:
    using OnEntry = std::function<void(const CpioEntry&)>;
    using OnData = std::function<void(const char* data, size_t size)>;
    using OnEnd = std::function<void()>;
    CpioReader(OnEntry onEntry, OnData onData, OnEnd onEnd)
        : onEntry_(std::move(onEntry)), onData_(std::move(onData)), onEnd_(std::move(onEnd)) {}

    void write(const char* data, size_t size);
    void finish() const;
    bool done() const { return state_ == State::Done; }

private:
    enum class State { Header, Name, NamePadding, Data, DataPadding, Done };
    void parseHeader();
    State state_ = State::Header;
    std::string pending_;       // the header or name while it is incomplete
    bool newc_ = false;
    size_t headerSize_ = 76;
    size_t nameSize_ = 0;
    uint64_t left_ = 0;         // data or padding still to come
    CpioEntry entry_;
    OnEntry onEntry_;
    OnData onData_;
    OnEnd onEnd_;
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
