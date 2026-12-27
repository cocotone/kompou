// The header structure of an .rpm (rpm.org, "Package Header format"): values by tag, of which a package has two, the signature
// and the header itself. Numbers are big-endian, and the entries are in the order of their tags.
#pragma once

#include <cstdint>
#include <map>
#include <string>
#include <vector>

namespace kompou::linuxpkg {

class RpmHeader {
public:
    void string(uint32_t tag, const std::string& s) { add(tag, 6, 1, s + '\0'); }
    void strings(uint32_t tag, const std::vector<std::string>& list);
    /// A text that can have translations; it has one, for the locale "C".
    void text(uint32_t tag, const std::string& s) { add(tag, 9, 1, s + '\0'); }
    void int16(uint32_t tag, const std::vector<uint16_t>& list);
    void int32(uint32_t tag, const std::vector<uint32_t>& list);
    void int64(uint32_t tag, uint64_t value);

    /// The whole structure, all of it in the immutable region `region` (62: the signature, 63: the header).
    std::string bytes(uint32_t region) const;

private:
    struct Entry { uint32_t type = 0, count = 0; std::string data; };
    void add(uint32_t tag, uint32_t type, size_t count, std::string data) { entries_[tag] = {type, uint32_t(count), std::move(data)}; }
    std::map<uint32_t, Entry> entries_;
};

} // namespace kompou::linuxpkg
