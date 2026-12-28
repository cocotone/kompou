// The tar archives of a .deb, in the GNU format that dpkg-deb writes: names longer than the 100 bytes of a header are in an
// entry of their own ("././@LongLink"). Everything is owned by root:root, and the output depends only on what is written.
#pragma once

#include <cstdint>
#include <functional>
#include <string>

namespace kompou::linuxpkg {

class TarWriter {
public:
    using Sink = std::function<void(const char* data, size_t size)>;
    TarWriter(Sink sink, int64_t time) : sink_(std::move(sink)), time_(time) {}

    void directory(const std::string& path, uint32_t mode);  // "./opt/": with the "/" at the end
    void link(const std::string& path, const std::string& target);
    /// The header of a file of `size` bytes (at most 8 GiB - 1); the data follows through data(), then endFile().
    void fileHeader(const std::string& path, uint32_t mode, uint64_t size);
    void data(const char* bytes, size_t size);
    void endFile();
    void file(const std::string& path, uint32_t mode, const std::string& bytes);
    /// The two empty blocks that end the archive.
    void finish();

private:
    void header(const std::string& path, uint32_t mode, uint64_t size, char type, const std::string& target);
    void longName(char type, const std::string& name);

    Sink sink_;
    int64_t time_;
    uint64_t written_ = 0;  // of the data of the file
};

} // namespace kompou::linuxpkg
