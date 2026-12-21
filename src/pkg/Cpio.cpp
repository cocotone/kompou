#include "pkg/Cpio.h"

#include <algorithm>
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
    uint32_t number = path == "TRAILER!!!" ? 0 : next_++;
    std::string h = "070707";
    h += octal(number >> 16, 6);         // c_dev
    h += octal(number & 0xFFFF, 6);      // c_ino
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

namespace {

uint64_t parseNumber(const std::string& field, int base) {
    uint64_t v = 0;
    for (char c : field) {
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        if (d >= base) throw std::runtime_error("cpio: a damaged header");
        v = v * uint64_t(base) + uint64_t(d);
    }
    return v;
}

} // namespace

void CpioReader::parseHeader() {
    const std::string& h = pending_;
    entry_ = CpioEntry();
    if (newc_) {
        auto f = [&](size_t i) { return parseNumber(h.substr(6 + 8 * i, 8), 16); };
        entry_.ino = f(0);
        entry_.mode = uint32_t(f(1));
        entry_.uid = uint32_t(f(2));
        entry_.gid = uint32_t(f(3));
        entry_.nlink = uint32_t(f(4));
        entry_.mtime = f(5);
        entry_.size = f(6);
        entry_.dev = f(7) << 32 | f(8);
        nameSize_ = size_t(f(11));
    } else {
        auto f = [&](size_t at, size_t n) { return parseNumber(h.substr(at, n), 8); };
        entry_.dev = f(6, 6);
        entry_.ino = f(12, 6);
        entry_.mode = uint32_t(f(18, 6));
        entry_.uid = uint32_t(f(24, 6));
        entry_.gid = uint32_t(f(30, 6));
        entry_.nlink = uint32_t(f(36, 6));
        entry_.mtime = f(48, 11);
        nameSize_ = size_t(f(59, 6));
        entry_.size = f(65, 11);
    }
    if (nameSize_ == 0 || nameSize_ > 65536) throw std::runtime_error("cpio: a damaged header (name size)");
}

void CpioReader::write(const char* p, size_t n) {
    // newc pads the header and name, and the data, to a multiple of 4 bytes; odc has no padding.
    auto afterData = [&] {
        onEnd_();
        left_ = newc_ ? (4 - entry_.size % 4) % 4 : 0;
        state_ = left_ ? State::DataPadding : State::Header;
    };
    auto startData = [&] {
        left_ = entry_.size;
        state_ = State::Data;
        if (left_ == 0) afterData();
    };
    while (n > 0) {
        switch (state_) {
        case State::Header: {
            if (pending_.size() < 6) {
                size_t take = std::min(n, 6 - pending_.size());
                pending_.append(p, take);
                p += take;
                n -= take;
                if (pending_.size() < 6) return;
                if (pending_ == "070707") newc_ = false, headerSize_ = 76;
                else if (pending_ == "070701" || pending_ == "070702") newc_ = true, headerSize_ = 110;
                else throw std::runtime_error("cpio: not a cpio archive, or a damaged one");
            }
            size_t take = std::min(n, headerSize_ - pending_.size());
            pending_.append(p, take);
            p += take;
            n -= take;
            if (pending_.size() < headerSize_) return;
            parseHeader();
            pending_.clear();
            state_ = State::Name;
            break;
        }
        case State::Name: {
            size_t take = std::min(n, nameSize_ - pending_.size());
            pending_.append(p, take);
            p += take;
            n -= take;
            if (pending_.size() < nameSize_) return;
            entry_.path = pending_.substr(0, pending_.find('\0'));
            pending_.clear();
            if (entry_.path == "TRAILER!!!") {
                state_ = State::Done;
                return;
            }
            onEntry_(entry_);
            left_ = newc_ ? (4 - (headerSize_ + nameSize_) % 4) % 4 : 0;
            if (left_) state_ = State::NamePadding;
            else startData();
            break;
        }
        case State::NamePadding:
        case State::DataPadding: {
            size_t take = size_t(std::min<uint64_t>(n, left_));
            p += take;
            n -= take;
            left_ -= take;
            if (left_) return;
            if (state_ == State::NamePadding) startData();
            else state_ = State::Header;
            break;
        }
        case State::Data: {
            size_t take = size_t(std::min<uint64_t>(n, left_));
            onData_(p, take);
            p += take;
            n -= take;
            left_ -= take;
            if (left_ == 0) afterData();
            break;
        }
        case State::Done:
            return;  // what follows the trailer (padding to a block) is ignored
        }
    }
}

void CpioReader::finish() const {
    if (state_ != State::Done) throw std::runtime_error("cpio: the archive ends early (no TRAILER!!!)");
}

} // namespace kompou::pkg
