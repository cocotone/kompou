#include "core/CpioReader.h"

#include <algorithm>
#include <stdexcept>

namespace kompou {

namespace {

constexpr size_t kOdcHeader = 76, kNewcHeader = 110;
constexpr size_t kMaxName = 4096;         // PATH_MAX of Linux; that of macOS is 1024
constexpr uint64_t kMaxLinkTarget = 4096;
constexpr uint64_t kMaxZeros = 1u << 20;  // after the last entry: tools fill up a block, of 512 bytes to some KB

uint64_t number(const std::string& header, size_t at, size_t size, int base) {
    uint64_t v = 0;
    for (size_t i = at; i < at + size; ++i) {
        char c = header[i];
        int d = c >= '0' && c <= '9' ? c - '0' : c >= 'a' && c <= 'f' ? c - 'a' + 10 : c >= 'A' && c <= 'F' ? c - 'A' + 10 : 99;
        if (d >= base) throw std::runtime_error("cpio: a damaged header");
        v = v * uint64_t(base) + uint64_t(d);
    }
    return v;
}

/// The zeros that pad `size` bytes to a multiple of 4 (newc).
uint64_t padding(uint64_t size) { return (4 - size % 4) % 4; }

} // namespace

bool CpioReader::collect(const char*& p, size_t& n, size_t size) {
    size_t take = std::min(n, size - pending_.size());
    pending_.append(p, take);
    p += take;
    n -= take;
    return pending_.size() == size;
}

void CpioReader::parseHeader() {
    entry_ = CpioEntry();
    uint64_t nameSize = 0;
    if (newc_) {
        auto f = [&](size_t i) { return number(pending_, 6 + 8 * i, 8, 16); };
        entry_.ino = f(0);
        entry_.mode = uint32_t(f(1));
        entry_.uid = uint32_t(f(2));
        entry_.gid = uint32_t(f(3));
        entry_.nlink = uint32_t(f(4));
        entry_.mtime = f(5);
        entry_.size = f(6);
        entry_.dev = f(7) << 32 | f(8);
        nameSize = f(11);
    } else {
        auto f = [&](size_t at, size_t size) { return number(pending_, at, size, 8); };
        entry_.dev = f(6, 6);
        entry_.ino = f(12, 6);
        entry_.mode = uint32_t(f(18, 6));
        entry_.uid = uint32_t(f(24, 6));
        entry_.gid = uint32_t(f(30, 6));
        entry_.nlink = uint32_t(f(36, 6));
        entry_.mtime = f(48, 11);
        nameSize = f(59, 6);
        entry_.size = f(65, 11);
    }
    if (nameSize < 2 || nameSize > kMaxName) throw std::runtime_error("cpio: a damaged header (the size of a name)");
    nameSize_ = size_t(nameSize);
}

void CpioReader::checkHardLink() {
    if (hardLinksAllowed_ || !newc_ || !entry_.isFile() || entry_.nlink < 2) return;
    const bool data = entry_.size > 0;
    if (hardLinks_.emplace(std::pair(entry_.dev, entry_.ino), data).first->second != data)
        throw std::runtime_error("cpio: " + entry_.path + " is a hard link whose data is stored with one of its names only (newc)");
}

void CpioReader::startData() {
    left_ = entry_.size;
    state_ = State::Data;
    if (!left_) endEntry();
}

void CpioReader::endEntry() {
    onEnd_();
    left_ = newc_ ? padding(entry_.size) : 0;
    state_ = left_ ? State::DataPadding : State::Header;
}

void CpioReader::write(const char* p, size_t n) {
    while (n > 0) {
        switch (state_) {
        case State::Header:
            if (pending_.size() < 6) {
                if (!collect(p, n, 6)) return;
                newc_ = pending_ == "070701" || pending_ == "070702";
                if (!newc_ && pending_ != "070707") throw std::runtime_error("cpio: not a cpio archive, or a damaged one");
            }
            if (!collect(p, n, newc_ ? kNewcHeader : kOdcHeader)) return;
            parseHeader();
            pending_.clear();
            state_ = State::Name;
            break;
        case State::Name:
            if (!collect(p, n, nameSize_)) return;
            // The zero byte at the end, and no other: another tool could take the name up to there.
            if (pending_.find('\0') != nameSize_ - 1) throw std::runtime_error("cpio: a damaged name");
            pending_.pop_back();
            entry_.path.swap(pending_);
            pending_.clear();
            if (entry_.path == "TRAILER!!!") {
                state_ = State::Done;
                left_ = kMaxZeros;
                break;
            }
            if (entry_.isLink() && entry_.size > kMaxLinkTarget) throw std::runtime_error("cpio: the target of the link " + entry_.path + " is too long");
            onEntry_(entry_);
            checkHardLink();
            left_ = newc_ ? padding(kNewcHeader + nameSize_) : 0;
            if (left_) state_ = State::NamePadding;
            else startData();
            break;
        case State::NamePadding:
        case State::DataPadding:
        case State::Data: {
            const size_t take = size_t(std::min<uint64_t>(n, left_));
            if (state_ == State::Data) onData_(p, take);
            p += take;
            n -= take;
            left_ -= take;
            if (left_) return;
            if (state_ == State::Data) endEntry();
            else if (state_ == State::NamePadding) startData();
            else state_ = State::Header;
            break;
        }
        case State::Done:
            if (n > left_ || std::any_of(p, p + n, [](char c) { return c != 0; })) throw std::runtime_error("cpio: data after the end of the archive");
            left_ -= n;
            return;
        }
    }
}

void CpioReader::finish() const {
    if (state_ != State::Done) throw std::runtime_error("cpio: the archive ends early");
}

} // namespace kompou
