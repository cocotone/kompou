// Reading a cpio archive: the Payload and Scripts of a .pkg, "odc" (070707) as Kompou and pkgbuild write it (pkg/Cpio.h) or "newc"
// (070701, 070702) of other tools, and the payload of an .rpm, which is always "newc" (linuxpkg/Rpm.h).
#pragma once

#include <cstddef>
#include <cstdint>
#include <functional>
#include <map>
#include <string>
#include <utility>

namespace kompou {

struct CpioEntry {
    std::string path;      // as stored: "./Library/Fonts/a.ttf", "."; nothing says that it stays below a folder
    uint32_t mode = 0;     // full st_mode
    uint32_t uid = 0, gid = 0, nlink = 0;
    uint64_t mtime = 0, size = 0;
    uint64_t dev = 0, ino = 0;
    bool isDirectory() const { return (mode & 0170000) == 0040000; }
    bool isLink() const { return (mode & 0170000) == 0120000; }
    bool isFile() const { return (mode & 0170000) == 0100000; }
};

/// Reads an archive that arrives in pieces. For each entry, `onEntry` gets its header, `onData` its data in pieces (that of
/// a symbolic link is its target), and `onEnd` is called when the entry is complete. The number of entries and the size of
/// their data have no limit here: the caller stops at its own, by an exception. Throws std::runtime_error when the archive
/// is damaged; finish() throws when it ends before the TRAILER!!! entry. After that entry only zeros may follow, up to 1 MB.
/// Of the names of one file (hard links), newc gives the data to the last one only, and the others look empty: such an archive is
/// refused, unless the caller says that it finds them itself (`hardLinks`: the same dev and ino, and an nlink above 1). odc has the
/// data with each name.
class CpioReader {
public:
    using OnEntry = std::function<void(const CpioEntry&)>;
    using OnData = std::function<void(const char* data, size_t size)>;
    using OnEnd = std::function<void()>;
    CpioReader(OnEntry onEntry, OnData onData, OnEnd onEnd, bool hardLinks = false)
        : hardLinksAllowed_(hardLinks), onEntry_(std::move(onEntry)), onData_(std::move(onData)), onEnd_(std::move(onEnd)) {}

    void write(const char* data, size_t size);
    void finish() const;

private:
    enum class State { Header, Name, NamePadding, Data, DataPadding, Done };
    /// Fills `pending_` up to `size` bytes; whether it has them all.
    bool collect(const char*& p, size_t& n, size_t size);
    void parseHeader();
    void checkHardLink();
    void startData();
    void endEntry();

    State state_ = State::Header;
    std::string pending_;  // the header or the name, while it is incomplete
    bool newc_ = false;
    size_t nameSize_ = 0;
    uint64_t left_ = 0;    // data or padding still to come, or zeros that may
    CpioEntry entry_;
    bool hardLinksAllowed_ = false;
    std::map<std::pair<uint64_t, uint64_t>, bool> hardLinks_;  // newc: the device and number of a file with several names -> whether it had data
    OnEntry onEntry_;
    OnData onData_;
    OnEnd onEnd_;
};

} // namespace kompou
