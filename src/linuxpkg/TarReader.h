// Reading a tar archive, the format of the two archives in a .deb (linuxpkg/Tar.h writes it), as dpkg does (deb(5)): the old format,
// ustar, and that of GNU with its long names ("././@LongLink") and large numbers. Others, such as pax headers, are refused.
#pragma once

#include <cstdint>
#include <functional>
#include <string>
#include <utility>

namespace kompou::linuxpkg {

struct TarEntry {
    enum class Kind { File, Directory, Link, HardLink, Special };
    std::string path;    // as stored: "./opt/example/", "."; nothing says that it stays below a folder
    std::string target;  // of a link, or the path of the entry that a hard link is
    Kind kind = Kind::File;
    char device = 0;     // of Special: c character device, b block device, p pipe
    uint32_t mode = 0;   // the permissions alone
    uint64_t uid = 0, gid = 0;
    std::string owner, group;
    uint64_t size = 0;   // of the data of a file; 0 for the others
    int64_t mtime = 0;
};

/// Reads an archive that arrives in pieces. For each entry, `onEntry` gets its header, `onData` the data of a file in pieces, and
/// `onEnd` is called when it is complete. The number of entries and the size of their data have no limit here: the caller stops at its
/// own, by an exception. Throws std::runtime_error when the archive is damaged; finish() throws when it ends early. After its
/// end only zeros may follow, up to 1 MB.
class TarReader {
public:
    using OnEntry = std::function<void(const TarEntry&)>;
    using OnData = std::function<void(const char* data, size_t size)>;
    using OnEnd = std::function<void()>;
    TarReader(OnEntry onEntry, OnData onData, OnEnd onEnd) : onEntry_(std::move(onEntry)), onData_(std::move(onData)), onEnd_(std::move(onEnd)) {}

    void write(const char* data, size_t size);
    void finish() const;

private:
    enum class State { Header, Data, LongName, Padding, Done };
    void header();
    void endData();

    State state_ = State::Header;
    std::string block_;        // the header, while it is incomplete
    std::string longPath_, longTarget_;
    std::string* long_ = nullptr;  // the one of these that is read
    uint64_t left_ = 0;        // data still to come, or zeros that may
    uint64_t padding_ = 0;     // after the data
    TarEntry entry_;
    OnEntry onEntry_;
    OnData onData_;
    OnEnd onEnd_;
};

} // namespace kompou::linuxpkg
