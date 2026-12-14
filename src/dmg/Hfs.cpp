#include "dmg/Hfs.h"

#include "core/Sha1.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::dmg {

namespace {

struct HfsDecomposition {
    char16_t codePoint;
    uint16_t offset;
    uint8_t length;
};
#include "dmg/HfsUnicodeTable.inc"

// Catalog node ids and record types (TN1150).
constexpr uint32_t kRootParentId = 1;
constexpr uint32_t kFirstUserId = 16;
constexpr uint16_t kFolderRecord = 1, kFileRecord = 2, kFolderThreadRecord = 3, kFileThreadRecord = 4;
constexpr uint16_t kThreadExists = 0x0002;
constexpr uint16_t kIsInvisible = 0x4000;
constexpr uint32_t kNodeSize = 4096;  // = kHfsBlockSize: one node per block
constexpr uint32_t kOwner = 99;       // "unknown"
constexpr int64_t kSeconds1904To1970 = 2082844800;

void put16(std::string& b, size_t o, uint16_t v) {
    b[o] = char(v >> 8);
    b[o + 1] = char(v);
}
void put32(std::string& b, size_t o, uint32_t v) {
    put16(b, o, uint16_t(v >> 16));
    put16(b, o + 2, uint16_t(v));
}
void put64(std::string& b, size_t o, uint64_t v) {
    put32(b, o, uint32_t(v >> 32));
    put32(b, o + 4, uint32_t(v));
}
std::string be16(uint16_t v) {
    std::string b(2, '\0');
    put16(b, 0, v);
    return b;
}
std::string be32(uint32_t v) {
    std::string b(4, '\0');
    put32(b, 0, v);
    return b;
}

std::vector<std::string> components(const std::string& path) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= path.size()) {
        size_t slash = path.find('/', start);
        if (slash == std::string::npos) slash = path.size();
        if (slash > start) out.push_back(path.substr(start, slash - start));
        start = slash + 1;
    }
    return out;
}

std::string join(const std::vector<std::string>& parts, size_t count) {
    std::string out;
    for (size_t i = 0; i < count; ++i) out += (i ? "/" : "") + parts[i];
    return out;
}

struct Key {
    uint32_t parent = 0;
    std::u16string name;
    bool operator<(const Key& o) const { return parent != o.parent ? parent < o.parent : name < o.name; }
};

/// keyLength, parentID, nodeName (HFSPlusCatalogKey).
std::string keyBytes(const Key& k) {
    std::string b = be16(uint16_t(6 + 2 * k.name.size())) + be32(k.parent) + be16(uint16_t(k.name.size()));
    for (char16_t c : k.name) b += be16(uint16_t(c));
    return b;
}

std::string nameBytes(const std::u16string& name) {
    std::string b = be16(uint16_t(name.size()));
    for (char16_t c : name) b += be16(uint16_t(c));
    return b;
}

/// HFSPlusForkData with one extent.
std::string forkData(uint64_t logicalSize, uint32_t startBlock, uint32_t blocks) {
    std::string b(80, '\0');
    put64(b, 0, logicalSize);
    put32(b, 8, kHfsBlockSize);  // clumpSize
    put32(b, 12, blocks);
    if (blocks) {
        put32(b, 16, startBlock);
        put32(b, 20, blocks);
    }
    return b;
}

/// HFSPlusBSDInfo.
std::string bsdInfo(uint32_t mode) {
    std::string b(16, '\0');
    put32(b, 0, kOwner);
    put32(b, 4, kOwner);
    put16(b, 10, uint16_t(mode));
    return b;
}

/// A B-tree node: descriptor, records, offsets from the end.
std::string node(int8_t kind, uint8_t height, const std::vector<std::string>& records, uint32_t fLink = 0, uint32_t bLink = 0) {
    std::string b(kNodeSize, '\0');
    put32(b, 0, fLink);
    put32(b, 4, bLink);
    b[8] = char(kind);
    b[9] = char(height);
    put16(b, 10, uint16_t(records.size()));
    size_t offset = 14;
    for (size_t i = 0; i < records.size(); ++i) {
        put16(b, kNodeSize - 2 * (i + 1), uint16_t(offset));
        b.replace(offset, records[i].size(), records[i]);
        offset += records[i].size();
    }
    put16(b, kNodeSize - 2 * (records.size() + 1), uint16_t(offset));
    return b;
}

bool fits(size_t bytes, size_t count) { return 14 + bytes + 2 * (count + 1) <= kNodeSize; }

struct BTreeHeader {
    uint16_t depth = 0;
    uint32_t root = 0, leafRecords = 0, firstLeaf = 0, lastLeaf = 0;
    uint16_t maxKeyLength = 0;
    uint32_t totalNodes = 0, usedNodes = 0;
    uint8_t compareType = 0;
    uint32_t attributes = 0;
};

/// The header node (node 0): the header record, the user data record and the map of used nodes.
std::string headerNode(const BTreeHeader& h) {
    std::string rec(106, '\0');
    put16(rec, 0, h.depth);
    put32(rec, 2, h.root);
    put32(rec, 6, h.leafRecords);
    put32(rec, 10, h.firstLeaf);
    put32(rec, 14, h.lastLeaf);
    put16(rec, 18, uint16_t(kNodeSize));
    put16(rec, 20, h.maxKeyLength);
    put32(rec, 22, h.totalNodes);
    put32(rec, 26, h.totalNodes - h.usedNodes);
    put32(rec, 32, h.totalNodes * kNodeSize);  // clumpSize
    rec[36] = 0;                                // btreeType: HFS
    rec[37] = char(h.compareType);
    put32(rec, 38, h.attributes);
    std::string map(kNodeSize - 256, '\0');
    if (h.totalNodes > map.size() * 8) throw std::length_error("too many B-tree nodes for one map record");
    for (uint32_t i = 0; i < h.usedNodes; ++i) map[i / 8] = char(uint8_t(map[i / 8]) | (0x80 >> (i % 8)));
    return node(1, 0, {rec, std::string(128, '\0'), map});
}

struct Item {
    std::string path;
    const HfsItem* source = nullptr;  // null: the root folder
    uint32_t id = 0, parent = 0;
    std::u16string name;
    uint32_t valence = 0;
    uint64_t size = 0;
    uint32_t startBlock = 0, blocks = 0;
};

/// The items in catalog id order, with ids, parents and names; the root folder first.
std::vector<Item> plan(const HfsVolume& v) {
    std::vector<std::pair<std::vector<std::string>, const HfsItem*>> sorted;
    for (auto& i : v.items) sorted.push_back({components(i.path), &i});
    std::sort(sorted.begin(), sorted.end(), [](auto& a, auto& b) { return a.first < b.first; });
    std::vector<Item> out(1);
    out[0].path = "";
    out[0].id = kHfsRootFolderId;
    out[0].parent = kRootParentId;
    out[0].name = hfsName(v.name);
    std::map<std::string, size_t> byPath = {{"", 0}};
    for (auto& [parts, item] : sorted) {
        if (parts.empty()) throw std::invalid_argument("an item without a name");
        std::string path = join(parts, parts.size());
        std::string parentPath = join(parts, parts.size() - 1);
        auto parent = byPath.find(parentPath);
        if (parent == byPath.end() || (parent->second != 0 && !out[parent->second].source->directory))
            throw std::invalid_argument("the folder of " + path + " is not listed");
        if (byPath.count(path)) throw std::invalid_argument(path + " is listed twice");
        Item x;
        x.path = path;
        x.source = item;
        x.id = kFirstUserId + uint32_t(out.size() - 1);
        x.parent = out[parent->second].id;
        x.name = hfsName(parts.back());
        if (x.name.size() > kHfsMaxName) throw std::invalid_argument("the name of " + path + " is too long");
        ++out[parent->second].valence;
        byPath[path] = out.size();
        out.push_back(std::move(x));
    }
    if (out[0].name.size() > kHfsMaxName) throw std::invalid_argument("the volume name is too long");
    return out;
}

std::string folderRecord(const Item& x, uint32_t time, bool hidden) {
    std::string b(88, '\0');
    put16(b, 0, kFolderRecord);
    put32(b, 4, x.valence);
    put32(b, 8, x.id);
    for (size_t o = 12; o < 28; o += 4) put32(b, o, time);  // create, content, attribute modification, access
    b.replace(32, 16, bsdInfo(0040000 | (x.source ? x.source->mode : 0755)));
    if (hidden) put16(b, 48 + 8, kIsInvisible);  // FolderInfo.finderFlags
    return b;
}

std::string fileRecord(const Item& x, uint32_t time) {
    std::string b(248, '\0');
    put16(b, 0, kFileRecord);
    put16(b, 2, kThreadExists);
    put32(b, 8, x.id);
    for (size_t o = 12; o < 28; o += 4) put32(b, o, time);
    b.replace(32, 16, bsdInfo(0100000 | x.source->mode));
    if (x.source->hidden) put16(b, 48 + 8, kIsInvisible);  // FileInfo.finderFlags
    b.replace(88, 80, forkData(x.size, x.startBlock, x.blocks));
    return b;
}

std::string threadRecord(uint16_t type, uint32_t parent, const std::u16string& name) {
    return be16(type) + be16(0) + be32(parent) + nameBytes(name);
}

struct Catalog {
    std::vector<std::string> nodes;  // node 0 is the header
    uint32_t usedNodes = 0, totalNodes = 0;
};

/// The catalog B-tree of the records, sorted by key.
Catalog catalog(std::vector<std::pair<Key, std::string>> records) {
    std::sort(records.begin(), records.end(), [](auto& a, auto& b) { return a.first < b.first; });
    // Leaves, filled in order.
    struct Level {
        std::vector<std::vector<std::string>> nodes;
        std::vector<Key> firstKeys;
    };
    Level leaves;
    size_t bytes = 0;
    for (auto& [key, data] : records) {
        std::string rec = keyBytes(key) + data;
        if (leaves.nodes.empty() || !fits(bytes + rec.size(), leaves.nodes.back().size() + 1)) {
            leaves.nodes.emplace_back();
            leaves.firstKeys.push_back(key);
            bytes = 0;
        }
        leaves.nodes.back().push_back(rec);
        bytes += rec.size();
    }
    // Index levels above them, until one node is the root.
    std::vector<Level> index;
    std::vector<std::vector<uint32_t>> numbers;  // node numbers of each level
    uint32_t next = 1;
    numbers.push_back({});
    for (size_t i = 0; i < leaves.nodes.size(); ++i) numbers[0].push_back(next++);
    const Level* below = &leaves;
    while (below->nodes.size() > 1) {
        Level up;
        size_t level = numbers.size() - 1;
        bytes = 0;
        for (size_t i = 0; i < below->nodes.size(); ++i) {
            std::string rec = keyBytes(below->firstKeys[i]) + be32(numbers[level][i]);
            if (up.nodes.empty() || !fits(bytes + rec.size(), up.nodes.back().size() + 1)) {
                up.nodes.emplace_back();
                up.firstKeys.push_back(below->firstKeys[i]);
                bytes = 0;
            }
            up.nodes.back().push_back(rec);
            bytes += rec.size();
        }
        numbers.push_back({});
        for (size_t i = 0; i < up.nodes.size(); ++i) numbers.back().push_back(next++);
        index.push_back(std::move(up));
        below = &index.back();
    }
    Catalog c;
    c.usedNodes = next;
    c.totalNodes = next + 4;
    BTreeHeader h;
    h.depth = uint16_t(index.size() + 1);
    h.root = numbers.back().empty() ? 0 : numbers.back()[0];
    h.leafRecords = uint32_t(records.size());
    h.firstLeaf = numbers[0].front();
    h.lastLeaf = numbers[0].back();
    h.maxKeyLength = 516;
    h.totalNodes = c.totalNodes;
    h.usedNodes = c.usedNodes;
    h.compareType = 0xBC;     // kHFSBinaryCompare
    h.attributes = 2 | 4;     // kBTBigKeysMask | kBTVariableIndexKeysMask
    c.nodes.push_back(headerNode(h));
    for (size_t i = 0; i < leaves.nodes.size(); ++i) {
        uint32_t fLink = i + 1 < leaves.nodes.size() ? numbers[0][i + 1] : 0;
        uint32_t bLink = i > 0 ? numbers[0][i - 1] : 0;
        c.nodes.push_back(node(-1, 1, leaves.nodes[i], fLink, bLink));
    }
    for (size_t l = 0; l < index.size(); ++l)
        for (size_t i = 0; i < index[l].nodes.size(); ++i) {
            uint32_t fLink = i + 1 < index[l].nodes.size() ? numbers[l + 1][i + 1] : 0;
            uint32_t bLink = i > 0 ? numbers[l + 1][i - 1] : 0;
            c.nodes.push_back(node(0, uint8_t(l + 2), index[l].nodes[i], fLink, bLink));
        }
    return c;
}

std::vector<std::pair<Key, std::string>> records(const std::vector<Item>& items, uint32_t time, bool rootHidden) {
    std::vector<std::pair<Key, std::string>> out;
    for (auto& x : items) {
        bool folder = !x.source || x.source->directory;
        out.push_back({{x.parent, x.name}, folder ? folderRecord(x, time, x.source ? x.source->hidden : rootHidden) : fileRecord(x, time)});
        out.push_back({{x.id, {}}, threadRecord(folder ? kFolderThreadRecord : kFileThreadRecord, x.parent, x.name)});
    }
    return out;
}

void diskError(Diagnostics& d, const std::string& out, const std::string& what) {
    d.error("KOMPOU4105", out, what, "Check that the source files can be read and that the output folder exists and can be written.");
}

} // namespace

std::u16string hfsName(const std::string& utf8) {
    std::u16string out;
    auto emit = [&](uint32_t cp) {
        if (cp == ':') cp = '/';
        if (cp >= 0xAC00 && cp < 0xAC00 + 11172) {  // Hangul syllables (the Unicode standard, 3.12)
            uint32_t s = cp - 0xAC00;
            out += char16_t(0x1100 + s / 588);
            out += char16_t(0x1161 + (s % 588) / 28);
            if (s % 28) out += char16_t(0x11A7 + s % 28);
            return;
        }
        if (cp < 0x10000) {
            auto end = std::end(kHfsDecompositions);
            auto it = std::lower_bound(std::begin(kHfsDecompositions), end, cp,
                                       [](const HfsDecomposition& e, uint32_t c) { return uint32_t(e.codePoint) < c; });
            if (it != end && it->codePoint == cp) {
                out.append(kHfsDecompositionPool + it->offset, it->length);
                return;
            }
            out += char16_t(cp);
            return;
        }
        cp -= 0x10000;
        out += char16_t(0xD800 + (cp >> 10));
        out += char16_t(0xDC00 + (cp & 0x3FF));
    };
    for (size_t i = 0; i < utf8.size();) {
        uint8_t c = uint8_t(utf8[i]);
        size_t n = c < 0x80 ? 1 : (c >> 5) == 6 ? 2 : (c >> 4) == 14 ? 3 : (c >> 3) == 30 ? 4 : 0;
        uint32_t cp = n == 1 ? c : n == 2 ? c & 0x1F : n == 3 ? c & 0x0F : c & 0x07;
        bool ok = n > 0 && i + n <= utf8.size();
        for (size_t k = 1; ok && k < n; ++k) {
            uint8_t cc = uint8_t(utf8[i + k]);
            ok = (cc & 0xC0) == 0x80;
            cp = cp << 6 | (cc & 0x3F);
        }
        static const uint32_t least[] = {0, 0, 0x80, 0x800, 0x10000};
        ok = ok && cp >= least[n] && cp <= 0x10FFFF && (cp < 0xD800 || cp > 0xDFFF);
        emit(ok ? cp : 0xFFFD);
        i += ok ? n : 1;
    }
    return out;
}

uint32_t hfsTime(int64_t unixTime) { return uint32_t(std::clamp<int64_t>(unixTime + kSeconds1904To1970, 0, 0xFFFFFFFF)); }

std::map<std::string, uint32_t> hfsCatalogIds(const HfsVolume& volume) {
    std::map<std::string, uint32_t> out;
    for (auto& x : plan(volume))
        if (x.source) out[x.path] = x.id;
    return out;
}

bool writeHfs(const HfsVolume& volume, const std::string& outPath, Diagnostics& d) {
    auto items = plan(volume);
    const uint32_t time = hfsTime(volume.time);
    uint32_t files = 0, folders = 0;
    uint64_t fileBlocks = 0;
    for (auto& x : items) {
        if (!x.source) continue;
        if (x.source->directory) {
            ++folders;
            continue;
        }
        ++files;
        if (x.source->source.empty()) {
            x.size = x.source->data.size();
        } else {
            std::error_code ec;
            x.size = fs::file_size(fs::u8path(x.source->source), ec);
            if (ec) {
                diskError(d, outPath, "cannot read " + x.source->source + ": " + ec.message());
                return false;
            }
        }
        uint64_t blocks = (x.size + kHfsBlockSize - 1) / kHfsBlockSize;
        if (blocks > 0xFFFFFFFFull) {
            diskError(d, outPath, x.source->source + " is too large for a volume");
            return false;
        }
        x.blocks = uint32_t(blocks);
        fileBlocks += blocks;
    }

    // The catalog's size does not depend on where the files are; lay out the volume, then write the records.
    const uint32_t catalogBlocks = catalog(records(items, time, false)).totalNodes;
    const uint32_t extentsBlocks = 4;
    const uint64_t freeBlocks = 16 + fileBlocks / 100;
    uint64_t fixed = 1 + extentsBlocks + catalogBlocks + fileBlocks + freeBlocks + 1;
    uint64_t total = std::max<uint64_t>(fixed + 1, 256);
    uint32_t allocationBlocks = 1;
    for (;;) {
        allocationBlocks = uint32_t((total + kHfsBlockSize * 8 - 1) / (kHfsBlockSize * 8));
        uint64_t need = std::max<uint64_t>(fixed + allocationBlocks, 256);
        if (need == total) break;
        total = need;
    }
    if (total > 0xFFFFFFFFull) {
        diskError(d, outPath, "the files are too large for a volume");
        return false;
    }
    const uint32_t totalBlocks = uint32_t(total);
    const uint32_t allocationStart = 1, extentsStart = allocationStart + allocationBlocks, catalogStart = extentsStart + extentsBlocks;
    uint32_t next = catalogStart + catalogBlocks;
    for (auto& x : items)
        if (x.blocks) {
            x.startBlock = next;
            next += x.blocks;
        }
    const uint32_t usedEnd = next;  // the first free block

    Catalog cat = catalog(records(items, time, false));
    BTreeHeader eh;
    eh.maxKeyLength = 10;
    eh.totalNodes = extentsBlocks;
    eh.usedNodes = 1;
    eh.attributes = 2;  // kBTBigKeysMask
    std::string extents = headerNode(eh);

    // The allocation bitmap: block 0, the special files, the file data and the last block.
    std::string bitmap(size_t(allocationBlocks) * kHfsBlockSize, '\0');
    auto mark = [&](uint32_t block) { bitmap[block / 8] = char(uint8_t(bitmap[block / 8]) | (0x80 >> (block % 8))); };
    for (uint32_t b = 0; b < usedEnd; ++b) mark(b);
    mark(totalBlocks - 1);
    const uint32_t free = totalBlocks - usedEnd - 1;

    // The volume header (HFSPlusVolumeHeader).
    std::string vh(512, '\0');
    put16(vh, 0, 0x4858);  // "HX"
    put16(vh, 2, 5);
    put32(vh, 4, 0x100);         // kHFSVolumeUnmountedBit
    put32(vh, 8, 0x31302E30);    // lastMountedVersion "10.0"
    put32(vh, 16, time);         // createDate
    put32(vh, 20, time);         // modifyDate
    put32(vh, 28, time);         // checkedDate
    put32(vh, 32, files);
    put32(vh, 36, folders);
    put32(vh, 40, kHfsBlockSize);
    put32(vh, 44, totalBlocks);
    put32(vh, 48, free);
    put32(vh, 52, usedEnd);      // nextAllocation
    put32(vh, 56, 65536);        // rsrcClumpSize
    put32(vh, 60, 65536);        // dataClumpSize
    put32(vh, 64, kFirstUserId + uint32_t(items.size() - 1));  // nextCatalogID
    put32(vh, 68, 1);            // writeCount
    put64(vh, 72, 1);            // encodingsBitmap: MacRoman
    if (volume.openWindow) put32(vh, 80 + 8, kHfsRootFolderId);  // finderInfo[2]: the folder to open
    // finderInfo[6..7]: the volume's 64-bit identifier, from what the volume holds.
    std::string idSource = volume.name + '\0' + std::to_string(volume.time);
    for (auto& x : items) idSource += '\0' + x.path + '\0' + std::to_string(x.size);
    vh.replace(80 + 24, 8, sha1Digest(idSource).substr(0, 8));
    vh.replace(112, 80, forkData(bitmap.size(), allocationStart, allocationBlocks));
    vh.replace(192, 80, forkData(uint64_t(extentsBlocks) * kNodeSize, extentsStart, extentsBlocks));
    vh.replace(272, 80, forkData(uint64_t(catalogBlocks) * kNodeSize, catalogStart, catalogBlocks));

    std::ofstream out(fs::u8path(outPath), std::ios::binary | std::ios::trunc);
    if (!out) {
        diskError(d, outPath, "cannot write " + outPath);
        return false;
    }
    auto zeros = [&](uint64_t n) {
        static const std::string block(kHfsBlockSize, '\0');
        for (; n >= block.size(); n -= block.size()) out.write(block.data(), std::streamsize(block.size()));
        out.write(block.data(), std::streamsize(n));
    };
    std::string first(kHfsBlockSize, '\0');
    first.replace(1024, 512, vh);
    out.write(first.data(), std::streamsize(first.size()));
    out.write(bitmap.data(), std::streamsize(bitmap.size()));
    out.write(extents.data(), std::streamsize(extents.size()));
    zeros(uint64_t(extentsBlocks - 1) * kNodeSize);
    for (auto& n : cat.nodes) out.write(n.data(), std::streamsize(n.size()));
    zeros(uint64_t(catalogBlocks - cat.nodes.size()) * kNodeSize);
    std::vector<char> buffer(1 << 20);
    for (auto& x : items) {
        if (!x.blocks) continue;
        if (x.source->source.empty()) {
            out.write(x.source->data.data(), std::streamsize(x.size));
        } else {
            std::ifstream in(fs::u8path(x.source->source), std::ios::binary);
            uint64_t left = x.size;
            while (in && left) {
                in.read(buffer.data(), std::streamsize(std::min<uint64_t>(left, buffer.size())));
                out.write(buffer.data(), in.gcount());
                left -= uint64_t(in.gcount());
            }
            if (left) {
                diskError(d, outPath, "cannot read " + x.source->source + " (it changed while the image was written?)");
                return false;
            }
        }
        zeros(uint64_t(x.blocks) * kHfsBlockSize - x.size);
    }
    zeros(uint64_t(totalBlocks - usedEnd - 1) * kHfsBlockSize);
    std::string last(kHfsBlockSize, '\0');
    last.replace(kHfsBlockSize - 1024, 512, vh);
    out.write(last.data(), std::streamsize(last.size()));
    out.close();
    if (!out) {
        diskError(d, outPath, "cannot write " + outPath + " (is the disk full?)");
        return false;
    }
    return true;
}

} // namespace kompou::dmg
