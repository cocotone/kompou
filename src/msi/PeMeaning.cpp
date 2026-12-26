#include "msi/PeMeaning.h"

#include "core/Text.h"
#include "core/Uuid.h"

#include <algorithm>
#include <cstdint>
#include <stdexcept>
#include <vector>

namespace kompou::msi {

namespace {

struct Malformed : std::runtime_error {
    Malformed() : std::runtime_error("malformed PE") {}
};

struct Reader {
    std::string_view d;
    void need(size_t at, size_t n) const {
        if (at > d.size() || n > d.size() - at) throw Malformed();
    }
    uint16_t u16(size_t at) const {
        need(at, 2);
        return uint16_t(uint8_t(d[at]) | uint8_t(d[at + 1]) << 8);
    }
    uint32_t u32(size_t at) const {
        need(at, 4);
        return uint32_t(u16(at)) | uint32_t(u16(at + 2)) << 16;
    }
    std::string_view bytes(size_t at, size_t n) const {
        need(at, n);
        return d.substr(at, n);
    }
};

/// Entries of the resource tree that are read, and bytes of JSON: more than any real program has.
constexpr size_t kMaxEntries = 262144, kMaxMeaning = 32 * 1024 * 1024;

struct Section {
    std::string name;
    uint32_t virtualSize = 0, virtualAddress = 0, rawSize = 0, rawPointer = 0, characteristics = 0;
};

std::string hexSha1(std::string_view data) {
    static const char* hex = "0123456789abcdef";
    std::string out;
    for (auto b : sha1(data)) {
        out += hex[b >> 4];
        out += hex[b & 15];
    }
    return out;
}

// UTF-16LE (a resource name) as UTF-8; an unpaired surrogate becomes U+FFFD.
std::string utf8(std::string_view utf16) {
    std::string out;
    auto unit = [&](size_t i) { return uint32_t(uint8_t(utf16[2 * i]) | uint8_t(utf16[2 * i + 1]) << 8); };
    size_t n = utf16.size() / 2;
    for (size_t i = 0; i < n; ++i) {
        uint32_t c = unit(i);
        if (c >= 0xD800 && c < 0xDC00 && i + 1 < n && unit(i + 1) >= 0xDC00 && unit(i + 1) < 0xE000) {
            c = 0x10000 + ((c - 0xD800) << 10) + (unit(i + 1) - 0xDC00);
            ++i;
        } else if (c >= 0xD800 && c < 0xE000) {
            c = 0xFFFD;
        }
        if (c < 0x80) out += char(c);
        else if (c < 0x800) out += {char(0xC0 | c >> 6), char(0x80 | (c & 0x3F))};
        else if (c < 0x10000) out += {char(0xE0 | c >> 12), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
        else out += {char(0xF0 | c >> 18), char(0x80 | (c >> 12 & 0x3F)), char(0x80 | (c >> 6 & 0x3F)), char(0x80 | (c & 0x3F))};
    }
    return out;
}

std::string meaning(std::string_view data) {
    Reader r{data};
    // Sections and resources can name the same bytes, and entries of the resource tree the same directory: a file of a few
    // KB would give gigabytes. Such a file has no meaning here, only its bytes.
    size_t hashed = 0, entries = 0;
    auto hash = [&](std::string_view bytes) {
        hashed += bytes.size();
        if (hashed / 4 > data.size()) throw Malformed();
        return hexSha1(bytes);
    };
    if (r.bytes(0, 2) != "MZ") throw Malformed();
    size_t pe = r.u32(0x3c);
    if (r.bytes(pe, 4) != std::string_view("PE\0\0", 4)) throw Malformed();
    uint16_t machine = r.u16(pe + 4);
    uint16_t count = r.u16(pe + 6);
    uint16_t optionalSize = r.u16(pe + 20);
    size_t opt = pe + 24;
    uint16_t magic = r.u16(opt);
    if (magic != 0x10b && magic != 0x20b) throw Malformed();
    size_t dirCountAt = opt + (magic == 0x20b ? 108 : 92);
    size_t dirsAt = dirCountAt + 4;
    uint32_t dirCount = std::min<uint32_t>(r.u32(dirCountAt), 16);
    if (dirsAt + 8 * size_t(dirCount) > opt + optionalSize) throw Malformed();

    std::vector<Section> sections;
    for (size_t i = 0, at = opt + optionalSize; i < count; ++i, at += 40) {
        Section s;
        auto name = r.bytes(at, 8);
        s.name = std::string(name.substr(0, std::min(name.find('\0'), name.size())));
        s.virtualSize = r.u32(at + 8);
        s.virtualAddress = r.u32(at + 12);
        s.rawSize = r.u32(at + 16);
        s.rawPointer = r.u32(at + 20);
        s.characteristics = r.u32(at + 36);
        sections.push_back(s);
    }
    auto sectionOf = [&](uint32_t rva) -> const Section* {
        for (auto& s : sections)
            if (rva >= s.virtualAddress && rva - s.virtualAddress < std::max(s.virtualSize, s.rawSize)) return &s;
        return nullptr;
    };
    auto place = [&](uint32_t rva) {
        auto* s = sectionOf(rva);
        if (!s) return "{\"rva\": " + std::to_string(rva) + "}";
        return "{\"section\": " + jsonQuote(s->name) + ", \"offset\": " + std::to_string(rva - s->virtualAddress) + "}";
    };

    uint32_t entryPoint = r.u32(opt + 16);
    std::string out = "{\"machine\": " + std::to_string(machine) + ", \"entry\": " + (entryPoint ? place(entryPoint) : "null");

    out += ", \"directories\": [";
    bool first = true;
    uint32_t resourceRva = 0;
    for (uint32_t i = 0; i < dirCount; ++i) {
        uint32_t rva = r.u32(dirsAt + 8 * i), size = r.u32(dirsAt + 8 * i + 4);
        if (i == 2) resourceRva = rva;
        if (i == 2 || i == 4 || (rva == 0 && size == 0)) continue;
        std::string p = place(rva);
        p.insert(1, "\"index\": " + std::to_string(i) + ", ");
        p.insert(p.size() - 1, ", \"size\": " + std::to_string(size));
        out += (first ? "" : ", ") + p;
        first = false;
    }

    const Section* rsrc = resourceRva ? sectionOf(resourceRva) : nullptr;
    out += "], \"sections\": [";
    first = true;
    for (auto& s : sections) {
        if (&s == rsrc) continue;
        uint32_t size = s.virtualSize ? std::min(s.virtualSize, s.rawSize) : s.rawSize;
        auto bytes = size ? r.bytes(s.rawPointer, size) : std::string_view();
        out += std::string(first ? "" : ", ") + "{\"name\": " + jsonQuote(s.name) + ", \"characteristics\": " +
               std::to_string(s.characteristics) + ", \"bytes\": " + std::to_string(size) + ", \"sha1\": \"" +
               hash(bytes) + "\"}";
        first = false;
    }

    out += "], \"resources\": [";
    if (rsrc) {
        size_t base = rsrc->rawPointer + (resourceRva - rsrc->virtualAddress);
        auto fileOf = [&](uint32_t rva) -> size_t {
            auto* s = sectionOf(rva);
            if (!s) throw Malformed();
            return size_t(s->rawPointer) + (rva - s->virtualAddress);
        };
        auto id = [&](uint32_t field) {
            if (!(field & 0x80000000u)) return std::to_string(field);
            size_t at = base + (field & 0x7fffffffu);
            return jsonQuote(utf8(r.bytes(at + 2, size_t(r.u16(at)) * 2)));
        };
        auto children = [&](size_t dir) {
            std::vector<std::pair<uint32_t, uint32_t>> c;
            size_t n = size_t(r.u16(dir + 12)) + r.u16(dir + 14);
            entries += n + 1;
            if (entries > kMaxEntries) throw Malformed();
            for (size_t i = 0; i < n; ++i) c.emplace_back(r.u32(dir + 16 + 8 * i), r.u32(dir + 20 + 8 * i));
            return c;
        };
        auto subdir = [&](uint32_t pointer) {
            if (!(pointer & 0x80000000u)) throw Malformed();
            return base + (pointer & 0x7fffffffu);
        };
        first = true;
        for (auto [type, typeDir] : children(base))
            for (auto [name, nameDir] : children(subdir(typeDir)))
                for (auto [lang, entry] : children(subdir(nameDir))) {
                    if (entry & 0x80000000u) throw Malformed();
                    size_t e = base + entry;
                    uint32_t rva = r.u32(e), size = r.u32(e + 4);
                    auto bytes = r.bytes(fileOf(rva), size);
                    out += std::string(first ? "" : ", ") + "{\"type\": " + id(type) + ", \"name\": " + id(name) +
                           ", \"language\": " + std::to_string(lang) + ", \"bytes\": " + std::to_string(size) +
                           ", \"sha1\": \"" + hash(bytes) + "\"}";
                    if (out.size() > kMaxMeaning) throw Malformed();
                    first = false;
                }
    }
    out += "]}";
    return out;
}

} // namespace

std::string peMeaningJson(std::string_view data) {
    if (data.size() < 0x40 || data.substr(0, 2) != "MZ") return "";
    try {
        return meaning(data);
    } catch (const Malformed&) {
        return "";
    }
}

} // namespace kompou::msi
