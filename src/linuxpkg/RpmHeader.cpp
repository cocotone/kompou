#include "linuxpkg/RpmHeader.h"

namespace kompou::linuxpkg {

namespace {

constexpr uint32_t kInt16 = 3, kInt32 = 4, kInt64 = 5, kBinary = 7, kStrings = 8;

void big(std::string& out, uint64_t v, int size) {
    for (int i = size; i-- > 0;) out += char(v >> (8 * i));
}

size_t alignment(uint32_t type) { return type == kInt16 ? 2 : type == kInt32 ? 4 : type == kInt64 ? 8 : 1; }

} // namespace

void RpmHeader::strings(uint32_t tag, const std::vector<std::string>& list) {
    if (list.empty()) return;  // an entry has one value or more
    std::string data;
    for (auto& s : list) data += s + '\0';
    add(tag, kStrings, list.size(), std::move(data));
}

void RpmHeader::int16(uint32_t tag, const std::vector<uint16_t>& list) {
    if (list.empty()) return;
    std::string data;
    for (auto v : list) big(data, v, 2);
    add(tag, kInt16, list.size(), std::move(data));
}

void RpmHeader::int32(uint32_t tag, const std::vector<uint32_t>& list) {
    if (list.empty()) return;
    std::string data;
    for (auto v : list) big(data, v, 4);
    add(tag, kInt32, list.size(), std::move(data));
}

void RpmHeader::int64(uint32_t tag, uint64_t value) {
    std::string data;
    big(data, value, 8);
    add(tag, kInt64, 1, std::move(data));
}

std::string RpmHeader::bytes(uint32_t region) const {
    constexpr uint32_t kEntry = 16;  // the size of an index entry, and of the trailer of the region
    std::string index, data;
    auto entry = [&](std::string& out, uint32_t tag, uint32_t type, uint32_t offset, uint32_t count) {
        for (auto v : {tag, type, offset, count}) big(out, v, 4);
    };
    for (auto& [tag, e] : entries_) {
        while (data.size() % alignment(e.type)) data += '\0';
        entry(index, tag, e.type, uint32_t(data.size()), e.count);
        data += e.data;
    }
    // The region: its entry is the first one and leads to the trailer, whose offset is the size of the index, negated.
    const auto count = uint32_t(entries_.size() + 1), trailer = uint32_t(data.size());
    entry(data, region, kBinary, 0u - count * kEntry, kEntry);
    std::string out("\x8E\xAD\xE8\x01\0\0\0\0", 8);
    big(out, count, 4);
    big(out, data.size(), 4);
    entry(out, region, kBinary, trailer, kEntry);
    return out + index + data;
}

} // namespace kompou::linuxpkg
