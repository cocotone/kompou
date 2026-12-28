#include "linuxpkg/RpmHeader.h"

#include "core/Bytes.h"

#include <cstddef>

namespace kompou::linuxpkg {

namespace {

constexpr uint32_t kInt16 = 3, kInt32 = 4, kInt64 = 5, kString = 6, kBinary = 7, kStrings = 8, kText = 9;
constexpr uint32_t kEntry = 16;  // the size of an index entry, and of the trailer of the region
const std::string kMagic("\x8E\xAD\xE8\x01\0\0\0\0", 8);

void big(std::string& out, uint64_t v, int size) {
    for (int i = size; i-- > 0;) out += char(v >> (8 * i));
}

uint32_t number(const std::string& bytes, size_t at) {
    uint32_t v = 0;
    for (size_t i = 0; i < 4; ++i) v = v << 8 | uint8_t(bytes.at(at + i));
    return v;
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

void RpmHeader::binary(uint32_t tag, const std::string& data) {
    if (!data.empty()) add(tag, kBinary, data.size(), data);
}

std::optional<std::string> RpmHeader::stringValue(uint32_t tag) const {
    auto it = entries_.find(tag);
    if (it == entries_.end() || it->second.type != kString) return std::nullopt;
    return it->second.data.substr(0, it->second.data.size() - 1);
}

std::vector<std::string> RpmHeader::stringValues(uint32_t tag) const {
    std::vector<std::string> out;
    auto it = entries_.find(tag);
    if (it == entries_.end() || (it->second.type != kString && it->second.type != kStrings && it->second.type != kText)) return out;
    const auto& data = it->second.data;
    for (size_t at = 0; at < data.size();) {
        const auto end = data.find('\0', at);  // add() has one after each string
        out.push_back(data.substr(at, end - at));
        at = end + 1;
    }
    return out;
}

std::vector<uint64_t> RpmHeader::numbers(uint32_t tag) const {
    std::vector<uint64_t> out;
    auto it = entries_.find(tag);
    if (it == entries_.end() || (it->second.type != kInt16 && it->second.type != kInt32 && it->second.type != kInt64)) return out;
    const auto size = alignment(it->second.type);
    for (size_t at = 0; at < it->second.data.size(); at += size) out.push_back(bigEndianAt(it->second.data, at, int(size)));
    return out;
}

std::optional<uint64_t> RpmHeader::sizeOf(const std::string& intro) {
    if (intro.size() < kIntro || intro.compare(0, kMagic.size(), kMagic) != 0) return std::nullopt;
    return kIntro + uint64_t(number(intro, 8)) * kEntry + number(intro, 12);
}

std::optional<RpmHeader> RpmHeader::parse(const std::string& bytes, uint32_t region) {
    if (sizeOf(bytes) != uint64_t(bytes.size())) return std::nullopt;
    const size_t count = number(bytes, 8), start = kIntro + count * kEntry;
    RpmHeader out;
    uint64_t size = 0;
    for (size_t i = 0; i < count; ++i) {
        const size_t entry = kIntro + i * kEntry;
        const uint32_t tag = number(bytes, entry), type = number(bytes, entry + 4), n = number(bytes, entry + 12);
        if (tag == region) continue;
        const uint64_t at = start + uint64_t(number(bytes, entry + 8));
        if (at >= bytes.size() || n == 0 || type == 0 || type > kText) return std::nullopt;
        uint64_t end = at;
        if (type == kString || type == kStrings || type == kText) {
            for (uint32_t s = 0; s < n; ++s) {
                auto zero = bytes.find('\0', size_t(end));
                if (zero == std::string::npos) return std::nullopt;
                end = zero + 1;
            }
        } else {
            end += uint64_t(n) * alignment(type);
        }
        // Entries that share their data could take far more memory than the structure has bytes.
        if (end > bytes.size() || (size += end - at) > bytes.size()) return std::nullopt;
        out.add(tag, type, n, bytes.substr(size_t(at), size_t(end - at)));
    }
    return out;
}

std::string RpmHeader::paddedBytes(uint32_t region) const {
    auto out = bytes(region);
    out.resize((out.size() + 7) / 8 * 8, '\0');
    return out;
}

std::string RpmHeader::bytes(uint32_t region) const {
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
    std::string out = kMagic;
    big(out, count, 4);
    big(out, data.size(), 4);
    entry(out, region, kBinary, trailer, kEntry);
    return out + index + data;
}

} // namespace kompou::linuxpkg
