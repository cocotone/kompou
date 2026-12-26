// Win32 compatibility layer: the resources of PE files. See Pe.h.
//
// The formats are those of the PE/COFF specification (learn.microsoft.com, "PE Format": the optional header, the
// section table, ".rsrc Section", "The .reloc Section") and of VS_VERSIONINFO ("VS_VERSIONINFO structure",
// "String", "Var"). Standard C++ only: the Windows job builds this file with MSVC too.
#include "Pe.h"

#include <algorithm>
#include <cstring>
#include <map>
#include <tuple>

namespace winapi::pe {

namespace {

constexpr size_t kNpos = size_t(-1);
constexpr uint32_t kDirResource = 2;
constexpr uint32_t kDirSecurity = 4;
constexpr uint32_t kDirBaseReloc = 5;
constexpr uint32_t kDirDebug = 6;

bool has(std::string_view s, size_t off, size_t n) { return off <= s.size() && n <= s.size() - off; }

uint16_t rd16(std::string_view s, size_t off) {
    return uint16_t(uint8_t(s[off]) | uint8_t(s[off + 1]) << 8);
}

uint32_t rd32(std::string_view s, size_t off) {
    return uint32_t(uint8_t(s[off])) | uint32_t(uint8_t(s[off + 1])) << 8 | uint32_t(uint8_t(s[off + 2])) << 16 |
           uint32_t(uint8_t(s[off + 3])) << 24;
}

void wr16(std::string& s, size_t off, uint16_t v) {
    s[off] = char(v & 0xFF);
    s[off + 1] = char(v >> 8);
}

void wr32(std::string& s, size_t off, uint32_t v) {
    for (int i = 0; i < 4; ++i) s[off + size_t(i)] = char((v >> (8 * i)) & 0xFF);
}

uint32_t alignUp(uint32_t v, uint32_t a) { return a ? (v + a - 1) / a * a : v; }

struct Section {
    std::string name;
    uint32_t virtualSize = 0, virtualAddress = 0, rawSize = 0, rawPointer = 0, characteristics = 0;
    size_t headerOffset = 0;
};

struct Headers {
    size_t optionalOffset = 0;
    bool plus = false;
    uint32_t sectionAlignment = 0, fileAlignment = 0;
    size_t checksumOffset = 0, sizeOfImageOffset = 0, sizeOfInitializedDataOffset = 0;
    size_t dataDirectoryOffset = 0;
    uint32_t dataDirectoryCount = 0;
    std::vector<Section> sections;
};

bool parseHeaders(std::string_view s, Headers& h, std::string& error) {
    if (!has(s, 0, 0x40) || s[0] != 'M' || s[1] != 'Z') {
        error = "not a PE file (no MZ header)";
        return false;
    }
    size_t pe = rd32(s, 0x3C);
    if (!has(s, pe, 24) || s.substr(pe, 4) != std::string_view("PE\0\0", 4)) {
        error = "not a PE file (no PE signature)";
        return false;
    }
    size_t coff = pe + 4;
    uint16_t sectionCount = rd16(s, coff + 2);
    uint16_t optionalSize = rd16(s, coff + 16);
    h.optionalOffset = coff + 20;
    if (!has(s, h.optionalOffset, optionalSize) || optionalSize < 2) {
        error = "truncated optional header";
        return false;
    }
    uint16_t magic = rd16(s, h.optionalOffset);
    if (magic != 0x10B && magic != 0x20B) {
        error = "unknown optional header";
        return false;
    }
    h.plus = magic == 0x20B;
    size_t countOffset = h.optionalOffset + (h.plus ? 108 : 92);
    if (optionalSize < (h.plus ? 112u : 96u)) {
        error = "truncated optional header";
        return false;
    }
    h.sectionAlignment = rd32(s, h.optionalOffset + 32);
    h.fileAlignment = rd32(s, h.optionalOffset + 36);
    h.sizeOfInitializedDataOffset = h.optionalOffset + 8;
    h.sizeOfImageOffset = h.optionalOffset + 56;
    h.checksumOffset = h.optionalOffset + 64;
    h.dataDirectoryCount = rd32(s, countOffset);
    h.dataDirectoryOffset = countOffset + 4;
    if (h.dataDirectoryCount > 16 || h.dataDirectoryOffset + size_t(h.dataDirectoryCount) * 8 > h.optionalOffset + optionalSize) {
        error = "malformed data directory";
        return false;
    }
    size_t table = h.optionalOffset + optionalSize;
    if (!has(s, table, size_t(sectionCount) * 40)) {
        error = "truncated section table";
        return false;
    }
    for (uint16_t i = 0; i < sectionCount; ++i) {
        size_t o = table + size_t(i) * 40;
        Section sec;
        sec.name = std::string(s.substr(o, 8).data(), strnlen(s.substr(o, 8).data(), 8));
        sec.virtualSize = rd32(s, o + 8);
        sec.virtualAddress = rd32(s, o + 12);
        sec.rawSize = rd32(s, o + 16);
        sec.rawPointer = rd32(s, o + 20);
        sec.characteristics = rd32(s, o + 36);
        sec.headerOffset = o;
        h.sections.push_back(sec);
    }
    return true;
}

bool directory(std::string_view s, const Headers& h, uint32_t index, uint32_t& rva, uint32_t& size) {
    if (index >= h.dataDirectoryCount) return false;
    rva = rd32(s, h.dataDirectoryOffset + size_t(index) * 8);
    size = rd32(s, h.dataDirectoryOffset + size_t(index) * 8 + 4);
    return rva != 0 || size != 0;
}

/// The file offset of `size` bytes at `rva`, or kNpos when they are not all in the raw data of one section.
size_t rvaToOffset(const Headers& h, uint32_t rva, uint32_t size) {
    for (auto& sec : h.sections) {
        if (rva < sec.virtualAddress) continue;
        uint64_t rel = uint64_t(rva) - sec.virtualAddress;
        if (rel + size <= sec.rawSize && rel + size <= std::max(sec.virtualSize, sec.rawSize))
            return size_t(sec.rawPointer + rel);
    }
    return kNpos;
}

char16_t upper(char16_t c) { return c >= u'a' && c <= u'z' ? char16_t(c - 32) : c; }

std::u16string upperAscii(const std::u16string& s) {
    std::u16string r = s;
    for (auto& c : r) c = upper(c);
    return r;
}

// --- reading ---------------------------------------------------------------------------------------------------------

struct Reader {
    std::string_view s;
    const Headers& h;
    size_t base;      // file offset of the resource directory
    uint32_t size;    // its size (the data directory's)
    std::vector<Resource>& out;
    std::string& error;
    size_t entries = 0, copied = 0;  // read so far, and bytes copied into `out`

    bool name(uint32_t field, ResourceId& id) {
        if (!(field & 0x80000000u)) {
            id = ResourceId::fromId(uint16_t(field & 0xFFFF));
            return true;
        }
        size_t o = base + (field & 0x7FFFFFFFu);
        if (!has(s, o, 2) || !has(s, o + 2, size_t(rd16(s, o)) * 2)) {
            error = "resource name out of the image";
            return false;
        }
        std::u16string n;
        for (size_t i = 0; i < rd16(s, o); ++i) n += char16_t(rd16(s, o + 2 + 2 * i));
        id = ResourceId::fromName(std::move(n));
        return true;
    }

    bool dir(uint32_t offset, int level, Resource& path) {
        size_t o = base + offset;
        if (offset >= size || !has(s, o, 16)) {
            error = "resource directory out of the image";
            return false;
        }
        size_t count = size_t(rd16(s, o + 12)) + rd16(s, o + 14);
        if (!has(s, o + 16, count * 8)) {
            error = "resource directory out of the image";
            return false;
        }
        // Entries can name the same directory or the same data: a file of a few KB would give gigabytes.
        entries += count + 1;
        if (entries > 262144) {
            error = "resource tree with too many entries";
            return false;
        }
        for (size_t i = 0; i < count; ++i) {
            size_t e = o + 16 + i * 8;
            uint32_t nameField = rd32(s, e), target = rd32(s, e + 4);
            if (level == 0 && !name(nameField, path.type)) return false;
            if (level == 1 && !name(nameField, path.name)) return false;
            if (level == 2) path.language = uint16_t(nameField & 0xFFFF);
            bool sub = (target & 0x80000000u) != 0;
            if (level < 2) {
                if (!sub) {
                    error = "resource tree deeper than type/name/language expected";
                    return false;
                }
                if (!dir(target & 0x7FFFFFFFu, level + 1, path)) return false;
                continue;
            }
            if (sub || target >= size || !has(s, base + target, 16)) {
                error = "malformed resource data entry";
                return false;
            }
            size_t d = base + target;
            uint32_t dataRva = rd32(s, d), dataSize = rd32(s, d + 4);
            size_t at = rvaToOffset(h, dataRva, dataSize);
            if (at == kNpos) {
                error = "resource data out of the image";
                return false;
            }
            copied += dataSize + (path.type.name.size() + path.name.name.size()) * 2;
            if (copied / 4 > s.size()) {
                error = "resources larger than the image";
                return false;
            }
            Resource r = path;
            r.codePage = rd32(s, d + 8);
            r.data = std::string(s.substr(at, dataSize));
            out.push_back(std::move(r));
        }
        return true;
    }
};

// --- writing ---------------------------------------------------------------------------------------------------------

/// The order of the loader's search: names (by their upper-case UTF-16 units) before IDs (by value).
bool idLess(const ResourceId& a, const ResourceId& b) {
    if (a.isId != b.isId) return !a.isId;
    if (a.isId) return a.id < b.id;
    return upperAscii(a.name) < upperAscii(b.name);
}

struct IdKey {
    ResourceId id;
    bool operator<(const IdKey& o) const { return idLess(id, o.id); }
};

using LangMap = std::map<uint16_t, const Resource*>;
using NameMap = std::map<IdKey, LangMap>;
using TypeMap = std::map<IdKey, NameMap>;

/// The resource section for `tree`, with the data's RVAs for a section at `sectionRva`.
std::string buildSection(const TypeMap& tree, uint32_t sectionRva) {
    // Directories (root, the type directories, the name directories), then the data entries, the strings and the data.
    size_t dirBytes = 16 + tree.size() * 8;
    size_t entries = 0;
    for (auto& [type, names] : tree) {
        dirBytes += 16 + names.size() * 8;
        for (auto& [name, langs] : names) {
            dirBytes += 16 + langs.size() * 8;
            entries += langs.size();
        }
    }
    size_t entryStart = dirBytes;
    size_t stringStart = entryStart + entries * 16;
    std::map<std::u16string, size_t> stringOffsets;
    size_t stringBytes = 0;
    auto addString = [&](const ResourceId& id) {
        if (id.isId || stringOffsets.count(id.name)) return;
        stringOffsets[id.name] = stringStart + stringBytes;
        stringBytes += 2 + id.name.size() * 2;
    };
    for (auto& [type, names] : tree) {
        addString(type.id);
        for (auto& [name, langs] : names) addString(name.id);
    }
    size_t dataStart = alignUp(uint32_t(stringStart + stringBytes), 8);
    size_t total = dataStart;
    for (auto& [type, names] : tree)
        for (auto& [name, langs] : names)
            for (auto& [lang, res] : langs) total = alignUp(uint32_t(total + res->data.size()), 8);

    std::string out(total, '\0');
    for (auto& [n, off] : stringOffsets) {
        wr16(out, off, uint16_t(n.size()));
        for (size_t i = 0; i < n.size(); ++i) wr16(out, off + 2 + 2 * i, uint16_t(n[i]));
    }
    auto nameField = [&](const ResourceId& id) -> uint32_t {
        return id.isId ? id.id : uint32_t(0x80000000u | stringOffsets.at(id.name));
    };
    auto writeDirHeader = [&](size_t at, size_t named, size_t ids) {
        wr16(out, at + 12, uint16_t(named));
        wr16(out, at + 14, uint16_t(ids));
    };
    auto counts = [](const auto& map) {
        size_t named = 0;
        for (auto& [k, v] : map) named += k.id.isId ? 0 : 1;
        return std::make_pair(named, map.size() - named);
    };

    size_t typeDirs = 16 + tree.size() * 8;
    size_t nameDirs = typeDirs;
    for (auto& [type, names] : tree) nameDirs += 16 + names.size() * 8;
    size_t entry = entryStart, data = dataStart;

    auto [rootNamed, rootIds] = counts(tree);
    writeDirHeader(0, rootNamed, rootIds);
    size_t ti = 0;
    for (auto& [type, names] : tree) {
        wr32(out, 16 + ti * 8, nameField(type.id));
        wr32(out, 16 + ti * 8 + 4, uint32_t(0x80000000u | typeDirs));
        auto [named, ids] = counts(names);
        writeDirHeader(typeDirs, named, ids);
        size_t ni = 0;
        for (auto& [name, langs] : names) {
            wr32(out, typeDirs + 16 + ni * 8, nameField(name.id));
            wr32(out, typeDirs + 16 + ni * 8 + 4, uint32_t(0x80000000u | nameDirs));
            writeDirHeader(nameDirs, 0, langs.size());
            size_t li = 0;
            for (auto& [lang, res] : langs) {
                wr32(out, nameDirs + 16 + li * 8, lang);
                wr32(out, nameDirs + 16 + li * 8 + 4, uint32_t(entry));
                wr32(out, entry, uint32_t(sectionRva + data));
                wr32(out, entry + 4, uint32_t(res->data.size()));
                wr32(out, entry + 8, res->codePage);
                std::copy(res->data.begin(), res->data.end(), out.begin() + std::ptrdiff_t(data));
                data = alignUp(uint32_t(data + res->data.size()), 8);
                entry += 16;
                ++li;
            }
            nameDirs += 16 + langs.size() * 8;
            ++ni;
        }
        typeDirs += 16 + names.size() * 8;
        ++ti;
    }
    return out;
}

// --- VS_VERSIONINFO ------------------------------------------------------------------------------------------------

struct Block {
    size_t start = 0, end = 0;  // [start, end) in the buffer
    std::u16string key;
    size_t valueOffset = 0, valueLength = 0;
    bool text = false;
    size_t childrenStart = 0;
};

size_t align4(size_t v) { return (v + 3) & ~size_t(3); }

bool parseBlock(std::string_view s, size_t start, size_t limit, Block& b) {
    if (start + 6 > limit) return false;
    size_t length = rd16(s, start);
    if (length < 6 || start + length > limit) return false;
    b.start = start;
    b.end = start + length;
    size_t valueLength = rd16(s, start + 2);
    b.text = rd16(s, start + 4) == 1;
    size_t p = start + 6;
    b.key.clear();
    for (;;) {
        if (p + 2 > b.end) return false;
        char16_t c = char16_t(rd16(s, p));
        p += 2;
        if (c == 0) break;
        b.key += c;
    }
    b.valueOffset = align4(p);
    b.valueLength = b.text ? valueLength * 2 : valueLength;
    if (b.valueOffset + b.valueLength > b.end) {
        if (valueLength != 0) return false;
        b.valueOffset = b.end;
    }
    b.childrenStart = align4(b.valueOffset + b.valueLength);
    return true;
}

bool keyEquals(const std::u16string& a, std::u16string_view b) {
    if (a.size() != b.size()) return false;
    for (size_t i = 0; i < a.size(); ++i)
        if (upper(a[i]) != upper(b[i])) return false;
    return true;
}

} // namespace

bool ResourceId::matches(const ResourceId& other) const {
    if (isId != other.isId) return false;
    return isId ? id == other.id : keyEquals(name, other.name);
}

bool isPe(std::string_view image) {
    Headers h;
    std::string error;
    return parseHeaders(image, h, error);
}

bool readResources(std::string_view image, std::vector<Resource>& out, std::string& error) {
    out.clear();
    Headers h;
    if (!parseHeaders(image, h, error)) return false;
    uint32_t rva = 0, size = 0;
    if (!directory(image, h, kDirResource, rva, size) || rva == 0) return true;
    size_t base = rvaToOffset(h, rva, 16);
    if (base == kNpos) {
        error = "resource directory out of the image";
        return false;
    }
    // The directory's size bounds the offsets inside it; some linkers write a size that is too small, so the rest of
    // the section counts too.
    for (auto& sec : h.sections)
        if (rva >= sec.virtualAddress && rva - sec.virtualAddress < sec.rawSize)
            size = std::max(size, sec.rawSize - (rva - sec.virtualAddress));
    Resource path;
    Reader reader{image, h, base, size, out, error};
    return reader.dir(0, 0, path);
}

uint32_t checksum(std::string_view image) {
    Headers h;
    std::string error;
    size_t skip = parseHeaders(image, h, error) ? h.checksumOffset : kNpos;
    uint64_t sum = 0;
    for (size_t i = 0; i < image.size(); i += 2) {
        if (i == skip || i == skip + 2) continue;
        uint32_t word = uint8_t(image[i]) | (i + 1 < image.size() ? uint32_t(uint8_t(image[i + 1])) << 8 : 0);
        sum += word;
        sum = (sum & 0xFFFF) + (sum >> 16);
    }
    sum = (sum & 0xFFFF) + (sum >> 16);
    return uint32_t(sum + image.size());
}

bool writeResources(std::string& image, const std::vector<Resource>& resources, std::string& error) {
    Headers h;
    if (!parseHeaders(image, h, error)) return false;
    uint32_t rsrcRva = 0, rsrcSize = 0;
    if (!directory(image, h, kDirResource, rsrcRva, rsrcSize) || rsrcRva == 0) {
        error = "the image has no resource section (adding one is not supported)";
        return false;
    }
    size_t r = kNpos;
    for (size_t i = 0; i < h.sections.size(); ++i)
        if (h.sections[i].virtualAddress == rsrcRva) r = i;
    if (r == kNpos) {
        error = "the resource directory does not start a section";
        return false;
    }
    uint32_t securityRva = 0, securitySize = 0;
    if (directory(image, h, kDirSecurity, securityRva, securitySize) && securitySize != 0) {
        error = "the image is signed (a certificate table); write the resources before signing";
        return false;
    }
    // The sections must follow each other in the file and in memory, the resource section and then only .reloc.
    for (size_t i = 0; i + 1 < h.sections.size(); ++i) {
        if (h.sections[i + 1].virtualAddress < h.sections[i].virtualAddress ||
            (h.sections[i + 1].rawSize && h.sections[i].rawSize &&
             h.sections[i + 1].rawPointer < h.sections[i].rawPointer + h.sections[i].rawSize)) {
            error = "the sections are not in order";
            return false;
        }
    }
    for (size_t i = r + 1; i < h.sections.size(); ++i)
        if (h.sections[i].name != ".reloc") {
            error = "a section other than .reloc follows the resource section (" + h.sections[i].name + ")";
            return false;
        }
    uint64_t end = 0;
    for (auto& sec : h.sections) end = std::max<uint64_t>(end, uint64_t(sec.rawPointer) + sec.rawSize);
    if (end != image.size()) {
        error = "the image has data after its last section";
        return false;
    }
    // What moves with the sections after the resource section: only the base relocations may point there.
    uint32_t movedFrom = h.sections[r].virtualAddress + std::max(h.sections[r].virtualSize, h.sections[r].rawSize);
    for (uint32_t i = 0; i < h.dataDirectoryCount; ++i) {
        uint32_t rva = 0, size = 0;
        if (i == kDirResource || i == kDirSecurity || i == kDirBaseReloc || !directory(image, h, i, rva, size)) continue;
        if (rva >= movedFrom) {
            error = "data directory " + std::to_string(i) + " is after the resource section";
            return false;
        }
    }
    uint32_t debugRva = 0, debugSize = 0;
    if (directory(image, h, kDirDebug, debugRva, debugSize)) {
        size_t at = rvaToOffset(h, debugRva, debugSize);
        for (size_t o = 0; at != kNpos && o + 28 <= debugSize; o += 28)
            if (rd32(image, at + o + 20) >= movedFrom) {
                error = "debug data is after the resource section";
                return false;
            }
    }

    // The tree, sorted as the loader searches it; the last of equal (type, name, language) wins. Names are written in
    // upper case, as UpdateResourceW writes them: the loader upper-cases the name it looks for and compares it with
    // the stored one case-sensitively, so it would not find a lower-case name, nor (its binary search going the wrong
    // way at one) some of the others.
    auto stored = [](const ResourceId& id) { return id.isId ? id : ResourceId::fromName(upperAscii(id.name)); };
    TypeMap tree;
    for (auto& res : resources) tree[IdKey{stored(res.type)}][IdKey{stored(res.name)}][res.language] = &res;
    std::string section = buildSection(tree, rsrcRva);

    Section& rs = h.sections[r];
    uint32_t newRaw = alignUp(uint32_t(section.size()), h.fileAlignment);
    std::string out = image.substr(0, rs.rawPointer);
    out += section;
    out.resize(out.size() + (newRaw - section.size()), '\0');
    uint32_t vaEnd = alignUp(rs.virtualAddress + uint32_t(section.size()), h.sectionAlignment);
    uint32_t rawEnd = rs.rawPointer + newRaw;
    uint32_t relocRva = 0, relocSize = 0;
    bool hasReloc = directory(image, h, kDirBaseReloc, relocRva, relocSize);
    uint32_t newRelocRva = relocRva;
    for (size_t i = r + 1; i < h.sections.size(); ++i) {
        Section& sec = h.sections[i];
        out += image.substr(sec.rawPointer, sec.rawSize);
        if (hasReloc && relocRva >= sec.virtualAddress && relocRva < sec.virtualAddress + std::max(sec.virtualSize, sec.rawSize))
            newRelocRva = vaEnd + (relocRva - sec.virtualAddress);
        wr32(out, sec.headerOffset + 12, vaEnd);
        wr32(out, sec.headerOffset + 20, sec.rawSize ? rawEnd : 0);
        sec.virtualAddress = vaEnd;
        vaEnd = alignUp(vaEnd + std::max(sec.virtualSize, 1u), h.sectionAlignment);
        rawEnd += sec.rawSize;
    }
    wr32(out, rs.headerOffset + 8, uint32_t(section.size()));
    wr32(out, rs.headerOffset + 16, newRaw);
    wr32(out, h.dataDirectoryOffset + kDirResource * 8 + 4, uint32_t(section.size()));
    if (hasReloc) wr32(out, h.dataDirectoryOffset + kDirBaseReloc * 8, newRelocRva);
    const Section& last = h.sections.back();
    uint32_t lastSize = r + 1 < h.sections.size() ? last.virtualSize : uint32_t(section.size());
    wr32(out, h.sizeOfImageOffset, alignUp(last.virtualAddress + std::max(lastSize, 1u), h.sectionAlignment));
    wr32(out, h.sizeOfInitializedDataOffset, rd32(out, h.sizeOfInitializedDataOffset) - rs.rawSize + newRaw);
    if (rd32(image, h.checksumOffset) != 0) wr32(out, h.checksumOffset, checksum(out));
    image = std::move(out);
    return true;
}

bool versionValue(std::string_view block, std::u16string_view path, size_t& offset, size_t& length, bool& text) {
    Block b;
    if (!parseBlock(block, 0, block.size(), b) || !keyEquals(b.key, u"VS_VERSION_INFO")) return false;
    size_t i = 0;
    while (i < path.size()) {
        if (path[i] == u'\\') {
            ++i;
            continue;
        }
        size_t j = path.find(u'\\', i);
        if (j == std::u16string_view::npos) j = path.size();
        std::u16string_view want = path.substr(i, j - i);
        i = j;
        bool found = false;
        for (size_t c = b.childrenStart; c < b.end;) {
            Block child;
            if (!parseBlock(block, c, b.end, child)) return false;
            if (keyEquals(child.key, want)) {
                b = child;
                found = true;
                break;
            }
            c = align4(child.end);
        }
        if (!found) return false;
    }
    offset = b.valueOffset;
    length = b.valueLength;
    text = b.text;
    return true;
}

} // namespace winapi::pe
