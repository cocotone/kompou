#include "linuxpkg/TarReader.h"

#include <algorithm>
#include <stdexcept>

namespace kompou::linuxpkg {

namespace {

constexpr size_t kBlock = 512;
constexpr uint64_t kMaxName = 4096;       // PATH_MAX of Linux
constexpr uint64_t kMaxZeros = 1u << 20;  // after the last entry: tools fill up a block, of 1 KB to some hundred KB

/// A text that ends with a zero byte or with the field.
std::string text(const std::string& block, size_t at, size_t size) {
    auto s = block.substr(at, size);
    return s.substr(0, s.find('\0'));
}

/// Octal digits between spaces or zero bytes, or in the format of GNU a binary number whose first bit is set.
uint64_t number(const std::string& block, size_t at, size_t size) {
    uint64_t v = 0;
    if (uint8_t(block[at]) & 0x80) {
        for (size_t i = 0; i < size; ++i) {
            if (v >> 55) throw std::runtime_error("tar: a number that is too large");  // also a negative one
            v = v << 8 | uint8_t(i ? block[at + i] : block[at] & 0x7F);
        }
        return v;
    }
    size_t i = at;
    const size_t end = at + size;
    while (i < end && block[i] == ' ') ++i;
    for (; i < end && block[i] >= '0' && block[i] <= '7'; ++i) v = v << 3 | uint64_t(block[i] - '0');  // up to 12 digits
    for (; i < end; ++i)
        if (block[i] != ' ' && block[i] != '\0') throw std::runtime_error("tar: a damaged header");
    return v;
}

} // namespace

void TarReader::header() {
    const auto& b = block_;
    uint64_t sum = 0;
    for (size_t i = 0; i < kBlock; ++i) sum += i >= 148 && i < 156 ? uint8_t(' ') : uint8_t(b[i]);
    if (number(b, 148, 8) != sum) throw std::runtime_error("tar: not a tar archive, or a damaged one");

    TarEntry e;
    e.path = text(b, 0, 100);
    e.target = text(b, 157, 100);
    e.mode = uint32_t(number(b, 100, 8) & 07777);
    e.uid = number(b, 108, 8);
    e.gid = number(b, 116, 8);
    const uint64_t size = number(b, 124, 12);
    e.mtime = int64_t(number(b, 136, 12));
    const bool ustar = b.compare(257, 6, std::string("ustar\0", 6)) == 0, gnu = b.compare(257, 6, "ustar ") == 0;
    if (ustar || gnu) {
        e.owner = text(b, 265, 32);
        e.group = text(b, 297, 32);
    }
    if (ustar)
        if (const auto prefix = text(b, 345, 155); !prefix.empty()) e.path = prefix + "/" + e.path;

    const char type = b[156];
    left_ = 0;
    if (type == 'L' || type == 'K') {
        long_ = type == 'L' ? &longPath_ : &longTarget_;
        if (!long_->empty() || size < 2 || size > kMaxName) throw std::runtime_error("tar: a damaged long name");
        left_ = size;
        padding_ = (kBlock - size % kBlock) % kBlock;
        state_ = State::LongName;
        return;
    }
    if (!longPath_.empty()) e.path = std::exchange(longPath_, {});
    if (!longTarget_.empty()) e.target = std::exchange(longTarget_, {});
    if (type == '0' || type == '\0' || type == '7') e.kind = !e.path.empty() && e.path.back() == '/' ? TarEntry::Kind::Directory : TarEntry::Kind::File;
    else if (type == '1') e.kind = TarEntry::Kind::HardLink;
    else if (type == '2') e.kind = TarEntry::Kind::Link;
    else if (type == '3' || type == '4' || type == '6') e.kind = TarEntry::Kind::Special, e.device = type == '3' ? 'c' : type == '4' ? 'b' : 'p';
    else if (type == '5') e.kind = TarEntry::Kind::Directory;
    else throw std::runtime_error("tar: an entry of a kind that a .deb cannot have (" + std::to_string(int(uint8_t(type))) + ")");
    if (e.path.empty()) throw std::runtime_error("tar: an entry without a name");
    if (e.kind == TarEntry::Kind::File) e.size = size;
    else if (size) throw std::runtime_error("tar: data of an entry that is no file");
    if (e.kind != TarEntry::Kind::Link && e.kind != TarEntry::Kind::HardLink) e.target.clear();
    entry_ = std::move(e);
    onEntry_(entry_);
    left_ = entry_.size;
    padding_ = (kBlock - left_ % kBlock) % kBlock;
    state_ = State::Data;
    if (!left_) endData();
}

void TarReader::endData() {
    if (state_ == State::LongName) {
        // The zero byte at the end, and no other: another tool could take the name up to there.
        if (long_->find('\0') != long_->size() - 1) throw std::runtime_error("tar: a damaged long name");
        long_->pop_back();
    } else {
        onEnd_();
    }
    left_ = padding_;
    state_ = left_ ? State::Padding : State::Header;
}

void TarReader::write(const char* p, size_t n) {
    while (n > 0) {
        if (state_ == State::Header) {
            const size_t take = std::min(n, kBlock - block_.size());
            block_.append(p, take);
            p += take;
            n -= take;
            if (block_.size() < kBlock) return;
            if (std::all_of(block_.begin(), block_.end(), [](char c) { return c == 0; })) {
                if (!longPath_.empty() || !longTarget_.empty()) throw std::runtime_error("tar: a long name without an entry");
                state_ = State::Done;
                left_ = kMaxZeros;
            } else {
                header();
            }
            block_.clear();
        } else if (state_ == State::Done) {
            if (n > left_ || std::any_of(p, p + n, [](char c) { return c != 0; })) throw std::runtime_error("tar: data after the end of the archive");
            left_ -= n;
            return;
        } else {
            const size_t take = size_t(std::min<uint64_t>(n, left_));
            if (state_ == State::Data) onData_(p, take);
            if (state_ == State::LongName) long_->append(p, take);
            p += take;
            n -= take;
            left_ -= take;
            if (left_) return;
            if (state_ == State::Padding) state_ = State::Header;
            else endData();
        }
    }
}

void TarReader::finish() const {
    if (state_ != State::Done) throw std::runtime_error("tar: the archive ends early");
}

} // namespace kompou::linuxpkg
