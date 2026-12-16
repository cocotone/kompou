#include "pkg/Cpio.h"

#include <array>
#include <stdexcept>

namespace kompou::pkg {

namespace {

/// `value` as `width` octal digits, zero-padded.
std::string octal(uint64_t value, int width) {
    std::string s(size_t(width), '0');
    for (int i = width - 1; i >= 0 && value; --i, value >>= 3) s[size_t(i)] = char('0' + (value & 7));
    if (value) throw std::length_error("cpio: value does not fit its field");
    return s;
}

const std::array<uint32_t, 256>& cksumTable() {
    static const std::array<uint32_t, 256> table = [] {
        std::array<uint32_t, 256> t{};
        for (uint32_t i = 0; i < 256; ++i) {
            uint32_t c = i << 24;
            for (int k = 0; k < 8; ++k) c = (c & 0x80000000u) ? (c << 1) ^ 0x04C11DB7u : c << 1;
            t[i] = c;
        }
        return t;
    }();
    return table;
}

} // namespace

void CpioWriter::put(const char* bytes, size_t size) {
    sink_(bytes, size);
    written_ += size;
}

void CpioWriter::header(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t nlink, uint32_t mtime,
                        uint64_t size) {
    if (pending_) throw std::logic_error("cpio: the data of the previous file is incomplete");
    if (size > kMaxFileSize) throw std::length_error("cpio: " + path + " is larger than 8 GiB");
    uint32_t inode = path == "TRAILER!!!" ? 0 : nextInode_++;
    std::string h = "070707";
    h += octal(0, 6);                    // c_dev
    h += octal(inode, 6);                // c_ino
    h += octal(mode, 6);                 // c_mode
    h += octal(uid, 6);                  // c_uid
    h += octal(gid, 6);                  // c_gid
    h += octal(nlink, 6);                // c_nlink
    h += octal(0, 6);                    // c_rdev
    h += octal(mtime, 11);               // c_mtime
    h += octal(path.size() + 1, 6);      // c_namesize, with the NUL
    h += octal(size, 11);                // c_filesize
    h += path;
    h += '\0';
    put(h.data(), h.size());
    pending_ = size;
}

void CpioWriter::directory(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime) {
    header(path, mode, uid, gid, 2, mtime, 0);
}

void CpioWriter::fileHeader(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime, uint64_t size) {
    header(path, mode, uid, gid, 1, mtime, size);
}

void CpioWriter::data(const char* bytes, size_t size) {
    if (size > pending_) throw std::logic_error("cpio: more data than the header says");
    put(bytes, size);
    pending_ -= size;
}

void CpioWriter::file(const std::string& path, uint32_t mode, uint32_t uid, uint32_t gid, uint32_t mtime, const std::string& bytes) {
    fileHeader(path, mode, uid, gid, mtime, bytes.size());
    data(bytes.data(), bytes.size());
}

void CpioWriter::finish() { header("TRAILER!!!", 0, 0, 0, 1, 0, 0); }

void PosixCksum::update(const void* data, size_t size) {
    auto& t = cksumTable();
    auto p = static_cast<const uint8_t*>(data);
    for (size_t i = 0; i < size; ++i) crc_ = (crc_ << 8) ^ t[((crc_ >> 24) ^ p[i]) & 0xFF];
    length_ += size;
}

uint32_t PosixCksum::value() const {
    auto& t = cksumTable();
    uint32_t crc = crc_;
    for (uint64_t n = length_; n; n >>= 8) crc = (crc << 8) ^ t[((crc >> 24) ^ uint32_t(n & 0xFF)) & 0xFF];
    return ~crc;
}

} // namespace kompou::pkg
