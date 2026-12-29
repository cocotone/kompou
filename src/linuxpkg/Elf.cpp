#include "linuxpkg/Elf.h"

namespace kompou::linuxpkg {

namespace {

constexpr uint64_t kMaxTable = 1 << 20;  // a dynamic section or a name longer than this is taken as damage

class Reader {
public:
    Reader(std::istream& in, bool wide, bool bigEndian) : in_(in), wide_(wide), big_(bigEndian) {}

    std::string bytes(uint64_t at, uint64_t size) {
        if (at > INT64_MAX || size > kMaxTable) return {};
        in_.clear();
        in_.seekg(std::streamoff(at));
        std::string out(size_t(size), '\0');
        in_.read(out.data(), std::streamsize(size));
        out.resize(size_t(in_.gcount() > 0 ? in_.gcount() : 0));
        return out;
    }
    uint64_t number(const std::string& s, uint64_t at, int size) const {
        if (at + uint64_t(size) > s.size()) return 0;
        uint64_t v = 0;
        for (int i = 0; i < size; ++i) v = v << 8 | uint8_t(s[size_t(at) + size_t(big_ ? i : size - 1 - i)]);
        return v;
    }
    /// A field at `narrow` in a 32-bit structure and at `wide` in a 64-bit one, of 4 or 8 bytes.
    uint64_t word(const std::string& s, uint64_t base, int narrow, int wide) const {
        return wide_ ? number(s, base + uint64_t(wide), 8) : number(s, base + uint64_t(narrow), 4);
    }
    std::string text(uint64_t at) {
        auto s = bytes(at, 4096);
        auto end = s.find('\0');
        return end == std::string::npos ? std::string() : s.substr(0, end);
    }

private:
    std::istream& in_;
    bool wide_, big_;
};

} // namespace

bool isElf(const std::string& start) { return start.size() >= 52 && start.compare(0, 4, "\x7F" "ELF") == 0; }

std::optional<Elf> readElf(std::istream& in) {
    const auto ident = Reader(in, false, false).bytes(0, 64);
    if (!isElf(ident)) return std::nullopt;
    const bool wide = ident[4] == 2;
    Reader r(in, wide, ident[5] == 2);
    Elf elf;
    elf.machine = uint16_t(r.number(ident, 18, 2));
    elf.wide = wide;

    // The program headers: the dynamic section, and where the addresses in it are in the file.
    const uint64_t headers = r.word(ident, 0, 28, 32), entry = r.number(ident, wide ? 54 : 42, 2), count = r.number(ident, wide ? 56 : 44, 2);
    if (entry < (wide ? 56u : 32u)) return elf;
    const auto table = r.bytes(headers, entry * count);
    struct Segment { uint64_t offset, address, size; };
    std::vector<Segment> loaded;
    std::string dynamic;
    for (uint64_t i = 0; i < count; ++i) {
        const uint64_t at = i * entry, type = r.number(table, at, 4);
        Segment s{r.word(table, at, 4, 8), r.word(table, at, 8, 16), r.word(table, at, 16, 32)};
        if (type == 1) loaded.push_back(s);
        if (type == 2) dynamic = r.bytes(s.offset, s.size);
    }

    const uint64_t pair = wide ? 16 : 8;
    std::vector<uint64_t> needed;
    uint64_t soname = 0, strings = 0, versions = 0, libraries = 0;
    bool named = false;
    for (uint64_t at = 0; at + pair <= dynamic.size(); at += pair) {
        const uint64_t tag = r.word(dynamic, at, 0, 0), value = r.word(dynamic, at, 4, 8);
        if (tag == 0) break;
        if (tag == 1) needed.push_back(value);
        if (tag == 5) strings = value;
        if (tag == 14) soname = value, named = true;
        if (tag == 0x6FFFFFFE) versions = value;
        if (tag == 0x6FFFFFFF) libraries = value;
    }
    auto inFile = [&](uint64_t address) -> std::optional<uint64_t> {
        for (auto& s : loaded)
            if (address >= s.address && address - s.address < s.size) return address - s.address + s.offset;
        return std::nullopt;
    };
    const auto text = inFile(strings);
    if (!text) return elf;
    for (auto n : needed)
        if (auto name = r.text(*text + n); !name.empty()) elf.needed.push_back(name);
    if (named) elf.soname = r.text(*text + soname);

    // Verneed: for each library a record and a list of its versions, both chained by the distance to the next one.
    constexpr int kMost = 4096;  // more records than this are taken as damage
    auto at = versions ? inFile(versions) : std::nullopt;
    int records = 0;
    for (uint64_t i = 0; at && i < libraries && ++records <= kMost; ++i) {
        const auto library = r.bytes(*at, 16);
        const auto name = r.text(*text + r.number(library, 4, 4));
        uint64_t versionAt = *at + r.number(library, 8, 4);
        for (uint64_t k = r.number(library, 2, 2); k > 0 && ++records <= kMost; --k) {
            const auto version = r.bytes(versionAt, 16);
            if (auto v = r.text(*text + r.number(version, 8, 4)); !name.empty() && !v.empty()) elf.versions.emplace_back(name, v);
            const uint64_t next = r.number(version, 12, 4);
            if (!next) break;
            versionAt += next;
        }
        const uint64_t next = r.number(library, 12, 4);
        if (!next) break;
        *at += next;
    }
    return elf;
}

} // namespace kompou::linuxpkg
