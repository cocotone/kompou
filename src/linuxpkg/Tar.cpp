#include "linuxpkg/Tar.h"

#include <cstring>

namespace kompou::linuxpkg {

namespace {

constexpr size_t kBlock = 512, kName = 100;

void octal(char* at, size_t digits, uint64_t value) {
    for (size_t i = digits; i-- > 0; value >>= 3) at[i] = char('0' + (value & 7));
}

} // namespace

void TarWriter::header(const std::string& path, uint32_t mode, uint64_t size, char type, const std::string& target) {
    if (target.size() > kName) longName('K', target);
    if (path.size() > kName) longName('L', path);
    char h[kBlock] = {};
    std::memcpy(h, path.data(), std::min(path.size(), kName));
    octal(h + 100, 7, mode);
    octal(h + 108, 7, 0);
    octal(h + 116, 7, 0);
    octal(h + 124, 11, size);
    octal(h + 136, 11, uint64_t(time_));
    h[156] = type;
    std::memcpy(h + 157, target.data(), std::min(target.size(), kName));
    std::memcpy(h + 257, "ustar  ", 8);
    std::memcpy(h + 265, "root", 4);
    std::memcpy(h + 297, "root", 4);
    // The checksum is the sum of the header with spaces in its place.
    std::memset(h + 148, ' ', 8);
    unsigned sum = 0;
    for (unsigned char c : h) sum += c;
    octal(h + 148, 6, sum);
    h[154] = '\0';
    sink_(h, kBlock);
    written_ = 0;
}

void TarWriter::longName(char type, const std::string& name) {
    const std::string bytes = name + '\0';
    header("././@LongLink", 0, bytes.size(), type, {});
    data(bytes.data(), bytes.size());
    endFile();
}

void TarWriter::directory(const std::string& path, uint32_t mode) { header(path, mode, 0, '5', {}); }
void TarWriter::link(const std::string& path, const std::string& target) { header(path, 0777, 0, '2', target); }
void TarWriter::fileHeader(const std::string& path, uint32_t mode, uint64_t size) { header(path, mode, size, '0', {}); }

void TarWriter::data(const char* bytes, size_t size) {
    sink_(bytes, size);
    written_ += size;
}

void TarWriter::endFile() {
    static const char zeros[kBlock] = {};
    if (auto rest = size_t(written_ % kBlock)) sink_(zeros, kBlock - rest);
    written_ = 0;
}

void TarWriter::file(const std::string& path, uint32_t mode, const std::string& bytes) {
    fileHeader(path, mode, bytes.size());
    data(bytes.data(), bytes.size());
    endFile();
}

void TarWriter::finish() {
    static const char zeros[2 * kBlock] = {};
    sink_(zeros, sizeof zeros);
}

} // namespace kompou::linuxpkg
