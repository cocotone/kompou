#include "dmg/Read.h"

#include "core/Compress.h"
#include "core/Xml.h"

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::dmg {

namespace {

constexpr uint64_t kSector = 512;

uint64_t be(const char* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v = v << 8 | uint8_t(p[i]);
    return v;
}
uint64_t be(const std::string& s, size_t at, int bytes) {
    if (at + size_t(bytes) > s.size()) throw std::runtime_error("a damaged structure (it ends early)");
    return be(s.data() + at, bytes);
}

std::string readAt(std::ifstream& in, uint64_t offset, uint64_t size) {
    std::string b(size_t(size), '\0');
    in.clear();
    in.seekg(std::streamoff(offset));
    in.read(b.data(), std::streamsize(size));
    if (uint64_t(in.gcount()) != size) throw std::runtime_error("the file ends early (truncated download?)");
    return b;
}

std::string base64Decode(const std::string& in) {
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;
        acc = acc << 6 | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((acc >> bits) & 0xFF);
        }
    }
    return out;
}

/// The value after <key>name</key> in a <dict> of a property list.
const xml::Node* plistValue(const xml::Node& dict, const std::string& name) {
    for (size_t i = 0; i + 1 < dict.children.size(); ++i)
        if (dict.children[i].name == "key" && dict.children[i].text == name) return &dict.children[i + 1];
    return nullptr;
}

std::string utf8(const std::u16string& s) {
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        uint32_t cp = s[i];
        if (cp >= 0xD800 && cp < 0xDC00 && i + 1 < s.size() && s[i + 1] >= 0xDC00 && s[i + 1] < 0xE000)
            cp = 0x10000 + ((cp - 0xD800) << 10) + (s[++i] - 0xDC00);
        if (cp < 0x80) {
            out += char(cp);
        } else if (cp < 0x800) {
            out += char(0xC0 | (cp >> 6));
            out += char(0x80 | (cp & 0x3F));
        } else if (cp < 0x10000) {
            out += char(0xE0 | (cp >> 12));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        } else {
            out += char(0xF0 | (cp >> 18));
            out += char(0x80 | ((cp >> 12) & 0x3F));
            out += char(0x80 | ((cp >> 6) & 0x3F));
            out += char(0x80 | (cp & 0x3F));
        }
    }
    return out;
}

std::u16string utf16At(const std::string& b, size_t at, size_t count) {
    std::u16string s;
    for (size_t i = 0; i < count; ++i) s += char16_t(be(b, at + 2 * i, 2));
    return s;
}

// ------------------------------------------------------------------ binary property lists

struct BPlist {
    std::string b;
    int offsetSize = 0, refSize = 0;
    uint64_t count = 0, top = 0, table = 0;

    explicit BPlist(std::string bytes) : b(std::move(bytes)) {
        if (b.size() < 40 || b.compare(0, 8, "bplist00") != 0) throw std::runtime_error("not a binary property list");
        size_t t = b.size() - 32;
        offsetSize = uint8_t(b[t + 6]);
        refSize = uint8_t(b[t + 7]);
        count = be(b, t + 8, 8);
        top = be(b, t + 16, 8);
        table = be(b, t + 24, 8);
        if (offsetSize < 1 || offsetSize > 8 || refSize < 1 || refSize > 8 || count > b.size() || table >= b.size())
            throw std::runtime_error("a damaged property list");
    }
    size_t offsetOf(uint64_t ref) const {
        if (ref >= count) throw std::runtime_error("a damaged property list");
        return size_t(be(b, size_t(table + ref * uint64_t(offsetSize)), offsetSize));
    }
    /// The count of an object at `at` with marker `m`, and where its content starts.
    std::pair<uint64_t, size_t> sized(size_t at) const {
        uint8_t m = uint8_t(b.at(at));
        if ((m & 0x0F) != 0x0F) return {m & 0x0Fu, at + 1};
        uint8_t im = uint8_t(b.at(at + 1));
        int n = 1 << (im & 0x0F);
        return {be(b, at + 2, n), at + 2 + size_t(n)};
    }
    /// A string, a number (as text) or "" for other objects.
    std::string scalar(uint64_t ref, double* number = nullptr) const {
        size_t at = offsetOf(ref);
        uint8_t m = uint8_t(b.at(at));
        switch (m >> 4) {
        case 0x1: {
            int n = 1 << (m & 0x0F);
            uint64_t v = be(b, at + 1, n);
            if (number) *number = double(int64_t(v));
            return std::to_string(int64_t(v));
        }
        case 0x2: {
            int n = 1 << (m & 0x0F);
            double v = 0;
            if (n == 8) {
                uint64_t bits = be(b, at + 1, 8);
                std::memcpy(&v, &bits, 8);
            } else if (n == 4) {
                uint32_t bits = uint32_t(be(b, at + 1, 4));
                float f;
                std::memcpy(&f, &bits, 4);
                v = f;
            }
            if (number) *number = v;
            return std::to_string(v);
        }
        case 0x5: {
            auto [n, start] = sized(at);
            if (start + n > b.size()) throw std::runtime_error("a damaged property list");
            return b.substr(start, size_t(n));
        }
        case 0x6: {
            auto [n, start] = sized(at);
            return utf8(utf16At(b, start, size_t(n)));
        }
        default:
            return {};
        }
    }
    /// The top dictionary: key -> object reference.
    std::map<std::string, uint64_t> dict() const {
        size_t at = offsetOf(top);
        if ((uint8_t(b.at(at)) >> 4) != 0xD) throw std::runtime_error("the property list is no dictionary");
        auto [n, start] = sized(at);
        std::map<std::string, uint64_t> out;
        for (uint64_t i = 0; i < n; ++i) {
            uint64_t key = be(b, start + size_t(i) * size_t(refSize), refSize);
            uint64_t value = be(b, start + size_t(n + i) * size_t(refSize), refSize);
            out[scalar(key)] = value;
        }
        return out;
    }
};

} // namespace

// ------------------------------------------------------------------ UDIF

void readUdif(const std::string& dmgPath, const std::string& rawPath) {
    std::ifstream in(fs::u8path(dmgPath), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + dmgPath);
    in.seekg(0, std::ios::end);
    uint64_t fileSize = uint64_t(in.tellg());
    if (fileSize < 512) throw std::runtime_error("not a disk image");
    std::string head = readAt(in, 0, std::min<uint64_t>(fileSize, 8));
    if (head == "encrcdsa" || head.compare(0, 7, "cdsaenc") == 0) throw std::runtime_error("the disk image is encrypted");
    std::string koly = readAt(in, fileSize - 512, 512);
    if (koly.compare(0, 4, "koly") != 0) throw std::runtime_error("not a UDIF disk image (.dmg)");
    uint64_t dataFork = be(koly, 24, 8);
    uint64_t xmlOffset = be(koly, 216, 8), xmlLength = be(koly, 224, 8);
    if (xmlLength == 0 || xmlLength > (uint64_t(64) << 20) || xmlOffset + xmlLength > fileSize)
        throw std::runtime_error("the disk image has no property list of its partitions");
    auto plist = xml::parse(readAt(in, xmlOffset, xmlLength));
    const xml::Node* dict = plist.child("dict");
    const xml::Node* fork = dict ? plistValue(*dict, "resource-fork") : nullptr;
    const xml::Node* blkx = fork ? plistValue(*fork, "blkx") : nullptr;
    if (!blkx || blkx->name != "array") throw std::runtime_error("the disk image lists no partitions (blkx)");
    // The partition with the volume: Apple_HFS (or HFSX), or the only one.
    const xml::Node* chosen = nullptr;
    bool apfs = false;
    for (auto& entry : blkx->children) {
        // hdiutil leaves Name empty and puts the name, in the language of the Mac, into CFName.
        std::string n;
        for (auto* key : {"Name", "CFName"})
            if (auto* name = plistValue(entry, key)) n += name->text + "\n";
        if (n.find("Apple_APFS") != std::string::npos) apfs = true;
        if (n.find("Apple_HFS") != std::string::npos && !chosen) chosen = &entry;
    }
    if (!chosen && apfs) throw std::runtime_error("the volume of the disk image is APFS, which Kompou does not read (only Mac OS Extended)");
    if (!chosen && blkx->children.size() == 1) chosen = &blkx->children[0];
    if (!chosen) throw std::runtime_error("the disk image has no Mac OS Extended partition");
    const xml::Node* data = plistValue(*chosen, "Data");
    if (!data) throw std::runtime_error("a partition without a block table");
    std::string mish = base64Decode(data->text);
    if (mish.size() < 204 || mish.compare(0, 4, "mish") != 0) throw std::runtime_error("a damaged block table (mish)");
    uint64_t sectors = be(mish, 16, 8);
    uint64_t dataOffset = be(mish, 24, 8);
    uint32_t chunks = uint32_t(be(mish, 200, 4));
    if (mish.size() < 204 + uint64_t(chunks) * 40) throw std::runtime_error("a damaged block table (mish)");

    std::ofstream out(fs::u8path(rawPath), std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + rawPath);
    for (uint32_t i = 0; i < chunks; ++i) {
        size_t o = 204 + size_t(i) * 40;
        uint32_t type = uint32_t(be(mish, o, 4));
        uint64_t sector = be(mish, o + 8, 8), count = be(mish, o + 16, 8);
        uint64_t offset = be(mish, o + 24, 8), length = be(mish, o + 32, 8);
        if (type == 0xFFFFFFFF) break;                                   // the end
        if (type == 0x7FFFFFFE || type == 0 || type == 2 || count == 0) continue;  // a comment; zeros
        if (sector + count > sectors) throw std::runtime_error("a damaged block table (a chunk beyond the partition)");
        uint64_t at = dataFork + dataOffset + offset;
        if (at + length > fileSize) throw std::runtime_error("the disk image ends early (truncated download?)");
        out.seekp(std::streamoff(sector * kSector));
        uint64_t expected = count * kSector, written = 0;
        if (type == 1) {
            if (length < expected) throw std::runtime_error("a damaged chunk");
            std::string bytes = readAt(in, at, expected);
            out.write(bytes.data(), std::streamsize(bytes.size()));
            written = expected;
        } else if (type == 0x80000005) {
            Inflater inflater(Inflater::Format::Zlib, [&](const char* p, size_t n) {
                if (written + n > expected) throw std::runtime_error("a chunk larger than it says");
                out.write(p, std::streamsize(n));
                written += n;
            });
            std::string bytes = readAt(in, at, length);
            inflater.write(bytes.data(), bytes.size());
            inflater.finish();
        } else {
            const char* kind = type == 0x80000004 ? "ADC" : type == 0x80000006 ? "bzip2" : type == 0x80000007 ? "LZFSE"
                               : type == 0x80000008 ? "LZMA" : "an unknown compression";
            throw std::runtime_error(std::string("the disk image is compressed with ") + kind +
                                     ", which Kompou does not read (only zlib: the UDZO format)");
        }
        if (written != expected) throw std::runtime_error("a chunk smaller than it says");
    }
    out.close();
    if (!out) throw std::runtime_error("cannot write " + rawPath);
    std::error_code ec;
    fs::resize_file(fs::u8path(rawPath), sectors * kSector, ec);  // zeros at the end
    if (ec) throw std::runtime_error("cannot write " + rawPath + ": " + ec.message());
}

// ------------------------------------------------------------------ HFS+

namespace {

struct Fork {
    uint64_t size = 0;
    uint32_t totalBlocks = 0;
    std::vector<std::pair<uint64_t, uint64_t>> extents;
};

Fork forkAt(const std::string& b, size_t at) {
    Fork f;
    f.size = be(b, at, 8);
    f.totalBlocks = uint32_t(be(b, at + 12, 4));
    uint64_t blocks = 0;
    for (size_t i = 0; i < 8; ++i) {
        uint32_t start = uint32_t(be(b, at + 16 + 8 * i, 4)), count = uint32_t(be(b, at + 20 + 8 * i, 4));
        if (count) f.extents.push_back({start, count});
        blocks += count;
    }
    if (blocks < f.totalBlocks) throw std::runtime_error("a file of the volume is in more than eight pieces, which Kompou does not read");
    return f;
}

void readFork(std::ifstream& in, const std::vector<std::pair<uint64_t, uint64_t>>& extents, uint64_t size, uint32_t blockSize,
              const std::function<void(const char*, size_t)>& sink) {
    std::string buf(size_t(1) << 20, '\0');
    for (auto& [start, count] : extents) {
        uint64_t left = std::min<uint64_t>(count * blockSize, size);
        in.clear();
        in.seekg(std::streamoff(start * blockSize));
        while (left) {
            size_t n = size_t(std::min<uint64_t>(left, buf.size()));
            in.read(buf.data(), std::streamsize(n));
            if (size_t(in.gcount()) != n) throw std::runtime_error("the volume ends early");
            sink(buf.data(), n);
            left -= n;
            size -= n;
        }
        if (!size) return;
    }
    if (size) throw std::runtime_error("a file of the volume is shorter than it says");
}

} // namespace

Volume readHfs(const std::string& rawPath) {
    std::ifstream in(fs::u8path(rawPath), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + rawPath);
    std::string vh = readAt(in, 1024, 512);
    std::string apfs = readAt(in, 32, 4);
    if (apfs == "NXSB") throw std::runtime_error("the volume is APFS, which Kompou does not read (only Mac OS Extended)");
    uint16_t signature = uint16_t(be(vh, 0, 2));
    if (signature == 0x4244) throw std::runtime_error("the volume is an HFS volume with a wrapper, which Kompou does not read");
    if (signature != 0x482B && signature != 0x4858) throw std::runtime_error("the volume is not Mac OS Extended (HFS+)");
    Volume v;
    v.blockSize = uint32_t(be(vh, 40, 4));
    if (v.blockSize < 512 || (v.blockSize & (v.blockSize - 1))) throw std::runtime_error("a damaged volume header");
    Fork catalogFork = forkAt(vh, 272);
    if (catalogFork.size > (uint64_t(256) << 20)) throw std::runtime_error("the catalog of the volume is too large");
    std::string catalog;
    readFork(in, catalogFork.extents, catalogFork.size, v.blockSize, [&](const char* p, size_t n) { catalog.append(p, n); });

    uint32_t nodeSize = uint32_t(be(catalog, 14 + 18, 2));
    uint32_t firstLeaf = uint32_t(be(catalog, 14 + 10, 4));
    if (nodeSize < 512 || catalog.size() % nodeSize) throw std::runtime_error("a damaged catalog");
    uint64_t nodes = catalog.size() / nodeSize;

    struct Rec {
        uint32_t parent = 0;
        std::string name;
        bool folder = false;
        VolumeFile file;
    };
    std::map<uint32_t, Rec> byId;
    uint64_t visited = 0;
    for (uint32_t node = firstLeaf; node; ++visited) {
        if (node >= nodes || visited > nodes) throw std::runtime_error("a damaged catalog");
        size_t base = size_t(node) * nodeSize;
        std::string n = catalog.substr(base, nodeSize);
        if (int8_t(n[8]) != -1) throw std::runtime_error("a damaged catalog (a leaf that is not one)");
        uint32_t records = uint32_t(be(n, 10, 2));
        for (uint32_t r = 0; r < records; ++r) {
            size_t at = size_t(be(n, nodeSize - 2 * (r + 1), 2));
            size_t keyLength = size_t(be(n, at, 2));
            uint32_t parent = uint32_t(be(n, at + 2, 4));
            size_t nameLength = size_t(be(n, at + 6, 2));
            std::u16string name = utf16At(n, at + 8, nameLength);
            size_t d = at + 2 + keyLength;
            uint16_t type = uint16_t(be(n, d, 2));
            if (type != 1 && type != 2) continue;  // threads
            Rec rec;
            rec.parent = parent;
            for (auto& c : name)
                if (c == u'/') c = u':';  // HFS+ stores ':' as '/'
            rec.name = utf8(name);
            uint32_t id = uint32_t(be(n, d + 8, 4));
            rec.file.mode = uint32_t(be(n, d + 42, 2)) & 07777;
            if (type == 1) {
                rec.folder = true;
                rec.file.directory = true;
            } else {
                std::string fdType = n.substr(d + 48, 4), creator = n.substr(d + 52, 4);
                rec.file.link = fdType == "slnk" && creator == "rhap";
                Fork data = forkAt(n, d + 88);
                rec.file.size = data.size;
                rec.file.extents = data.extents;
            }
            byId[id] = rec;
        }
        node = uint32_t(be(n, 0, 4));
    }
    // The paths; names with control characters are the folders of HFS+ itself (private data, the journal).
    std::function<std::string(uint32_t, int)> pathOf = [&](uint32_t id, int depth) -> std::string {
        auto it = byId.find(id);
        if (it == byId.end() || depth > 256) return "\x01";
        if (it->second.parent == 1) return "";
        std::string up = pathOf(it->second.parent, depth + 1);
        if (up == "\x01") return up;
        return up.empty() ? it->second.name : up + "/" + it->second.name;
    };
    for (auto& [id, rec] : byId) {
        if (rec.parent == 1) {
            v.name = rec.name;
            continue;
        }
        std::string p = pathOf(id, 0);
        if (p == "\x01" || std::any_of(p.begin(), p.end(), [](char c) { return uint8_t(c) < 0x20; })) continue;
        rec.file.path = p;
        v.files.push_back(rec.file);
    }
    std::sort(v.files.begin(), v.files.end(), [](auto& a, auto& b) { return a.path < b.path; });
    return v;
}

void extractFile(const std::string& rawPath, const Volume& volume, const VolumeFile& file, const std::string& outPath) {
    std::ifstream in(fs::u8path(rawPath), std::ios::binary);
    std::ofstream out(fs::u8path(outPath), std::ios::binary | std::ios::trunc);
    if (!in || !out) throw std::runtime_error("cannot write " + outPath);
    readFork(in, file.extents, file.size, volume.blockSize, [&](const char* p, size_t n) { out.write(p, std::streamsize(n)); });
    out.close();
    if (!out) throw std::runtime_error("cannot write " + outPath);
}

// ------------------------------------------------------------------ .DS_Store

FinderSettings readDsStore(const std::string& file) {
    FinderSettings s;
    if (file.size() < 36 || file.compare(4, 4, "Bud1") != 0) throw std::runtime_error("not a .DS_Store file");
    const std::string b = file.substr(4);  // offsets count from here
    auto block = [&](uint32_t address) -> std::string {
        size_t offset = address & ~0x1Fu, size = size_t(1) << (address & 0x1F);
        if (offset + size > b.size()) throw std::runtime_error("a damaged .DS_Store");
        return b.substr(offset, size);
    };
    uint32_t infoOffset = uint32_t(be(b, 4, 4)), infoSize = uint32_t(be(b, 8, 4));
    if (size_t(infoOffset) + infoSize > b.size()) throw std::runtime_error("a damaged .DS_Store");
    std::string info = b.substr(infoOffset, infoSize);
    uint32_t count = uint32_t(be(info, 0, 4));
    std::vector<uint32_t> addresses;
    for (uint32_t i = 0; i < count; ++i) addresses.push_back(uint32_t(be(info, 8 + 4 * i, 4)));
    size_t at = 8 + 4 * size_t((count + 255) / 256 * 256);
    uint32_t entries = uint32_t(be(info, at, 4));
    at += 4;
    uint32_t dsdb = UINT32_MAX;
    for (uint32_t i = 0; i < entries; ++i) {
        size_t len = uint8_t(info.at(at));
        std::string name = info.substr(at + 1, len);
        uint32_t id = uint32_t(be(info, at + 1 + len, 4));
        at += 1 + len + 4;
        if (name == "DSDB") dsdb = id;
    }
    if (dsdb >= addresses.size()) throw std::runtime_error("a .DS_Store without records");
    std::string db = block(addresses[dsdb]);
    uint32_t root = uint32_t(be(db, 0, 4));

    std::function<void(uint32_t, int)> walk = [&](uint32_t id, int depth) {
        if (id >= addresses.size() || depth > 32) throw std::runtime_error("a damaged .DS_Store");
        std::string node = block(addresses[id]);
        uint32_t next = uint32_t(be(node, 0, 4)), records = uint32_t(be(node, 4, 4));
        size_t p = 8;
        for (uint32_t r = 0; r < records; ++r) {
            if (next) {
                walk(uint32_t(be(node, p, 4)), depth + 1);
                p += 4;
            }
            size_t nameLength = size_t(be(node, p, 4));
            std::u16string name = utf16At(node, p + 4, nameLength);
            p += 4 + 2 * nameLength;
            std::string code = node.substr(p, 4), type = node.substr(p + 4, 4);
            p += 8;
            std::string blob;
            if (type == "long" || type == "shor" || type == "type") p += 4;
            else if (type == "bool") p += 1;
            else if (type == "comp" || type == "dutc") p += 8;
            else if (type == "ustr") p += 4 + 2 * size_t(be(node, p, 4));
            else if (type == "blob") {
                size_t n = size_t(be(node, p, 4));
                blob = node.substr(p + 4, n);
                p += 4 + n;
            } else throw std::runtime_error("a .DS_Store record of an unknown type");
            if (name != u"." || blob.empty()) continue;
            if (code == "bwsp") {
                BPlist plist(blob);
                auto d = plist.dict();
                if (auto it = d.find("WindowBounds"); it != d.end()) {
                    // "{{x, y}, {w, h}}": the last two numbers.
                    std::string bounds = plist.scalar(it->second);
                    std::vector<int> numbers;
                    for (size_t i = 0; i < bounds.size();) {
                        if ((bounds[i] >= '0' && bounds[i] <= '9') || bounds[i] == '-') {
                            size_t end = i + 1;
                            while (end < bounds.size() && bounds[end] >= '0' && bounds[end] <= '9') ++end;
                            numbers.push_back(std::atoi(bounds.substr(i, end - i).c_str()));
                            i = end;
                        } else {
                            ++i;
                        }
                    }
                    if (numbers.size() == 4) {
                        s.width = numbers[2];
                        s.height = numbers[3];
                    }
                }
            } else if (code == "icvp") {
                BPlist plist(blob);
                auto d = plist.dict();
                if (auto it = d.find("iconSize"); it != d.end()) {
                    double v = 0;
                    plist.scalar(it->second, &v);
                    s.iconSize = int(v + 0.5);
                }
            }
        }
        if (next) walk(next, depth + 1);
    };
    walk(root, 0);
    return s;
}

} // namespace kompou::dmg
