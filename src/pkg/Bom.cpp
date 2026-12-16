#include "pkg/Bom.h"

#include <algorithm>
#include <iterator>
#include <map>
#include <stdexcept>

namespace kompou::pkg {

namespace {

constexpr uint32_t kTreeBlockSize = 4096;
constexpr uint32_t kVIndexBlockSize = 128;
constexpr size_t kNodeHeader = 12;  // isLeaf u16, count u16, forward u32, backward u32
constexpr size_t kEntriesPerNode = (kTreeBlockSize - kNodeHeader) / 8;

void be16(std::string& out, uint32_t v) {
    out += char(uint8_t(v >> 8));
    out += char(uint8_t(v));
}

void be32(std::string& out, uint32_t v) {
    for (int s = 24; s >= 0; s -= 8) out += char(uint8_t(v >> s));
}

void putBe32(std::string& out, size_t at, uint32_t v) {
    for (int i = 0; i < 4; ++i) out[at + size_t(i)] = char(uint8_t(v >> (24 - 8 * i)));
}

std::string parentOf(const std::string& path) {
    auto slash = path.rfind('/');
    return slash == std::string::npos ? std::string() : path.substr(0, slash);
}

std::string nameOf(const std::string& path) {
    auto slash = path.rfind('/');
    return slash == std::string::npos ? path : path.substr(slash + 1);
}

class Blocks {
public:
    Blocks() { blocks_.emplace_back(); }  // block 0: null
    uint32_t add(std::string data) {
        blocks_.push_back(std::move(data));
        return uint32_t(blocks_.size() - 1);
    }
    std::string& at(uint32_t i) { return blocks_[i]; }
    const std::vector<std::string>& all() const { return blocks_; }

private:
    std::vector<std::string> blocks_;
};

std::string tree(uint32_t child, uint32_t blockSize, uint32_t pathCount) {
    std::string t = "tree";
    be32(t, 1);
    be32(t, child);
    be32(t, blockSize);
    be32(t, pathCount);
    t += '\0';
    return t;
}

/// A tree node of `size` bytes (zero-padded).
std::string node(bool leaf, const std::vector<std::pair<uint32_t, uint32_t>>& entries, uint32_t forward, uint32_t backward,
                 uint32_t size) {
    std::string n;
    be16(n, leaf ? 1 : 0);
    be16(n, uint32_t(entries.size()));
    be32(n, forward);
    be32(n, backward);
    for (auto& [a, b] : entries) {
        be32(n, a);
        be32(n, b);
    }
    n.resize(size, '\0');
    return n;
}

std::string record(const BomEntry& e) {
    std::string r;
    r += char(e.directory ? 2 : e.link.empty() ? 1 : 3);  // type: 1 file, 2 directory, 3 symbolic link
    r += char(1);
    be16(r, 0x000F);                 // architecture: not a Mach-O file with slices
    be16(r, e.mode & 0xFFFF);
    be32(r, e.uid);
    be32(r, e.gid);
    be32(r, e.mtime);
    be32(r, e.directory ? 0 : uint32_t(e.size));
    r += char(1);
    be32(r, e.directory ? 0 : e.cksum);
    be32(r, e.link.empty() ? 0 : uint32_t(e.link.size() + 1));  // length of the link name, with the NUL
    if (!e.link.empty()) {
        r += e.link;
        r += '\0';
        be32(r, 0);
    }
    if (!e.directory) be32(r, 0);    // files: 4 more bytes (0 unless the file has architectures)
    return r;
}

} // namespace

bool payloadPathLess(const std::string& a, const std::string& b) {
    size_t i = 0, j = 0;
    for (;;) {
        if (i >= a.size() || j >= b.size()) return i >= a.size() && j < b.size();
        size_t ea = a.find('/', i), eb = b.find('/', j);
        if (ea == std::string::npos) ea = a.size();
        if (eb == std::string::npos) eb = b.size();
        int c = a.compare(i, ea - i, b, j, eb - j);
        if (c != 0) return c < 0;
        i = ea + 1;
        j = eb + 1;
        if (ea == a.size() || eb == b.size()) return ea == a.size() && eb < b.size();
    }
}

std::string writeBom(const std::vector<BomEntry>& input) {
    std::vector<const BomEntry*> entries;
    for (auto& e : input) entries.push_back(&e);
    std::sort(entries.begin(), entries.end(), [](auto* x, auto* y) { return payloadPathLess(x->path, y->path); });
    if (entries.empty() || entries.front()->path != ".") throw std::invalid_argument("Bom: no \".\" entry");

    // Path ids in payload order, "." first (1); the parent of "." is 0.
    std::map<std::string, uint32_t> ids;
    for (auto* e : entries) {
        if (!ids.emplace(e->path, uint32_t(ids.size() + 1)).second) throw std::invalid_argument("Bom: " + e->path + " twice");
        if (e->path != "." && !ids.count(parentOf(e->path)))
            throw std::invalid_argument("Bom: the parent of " + e->path + " is missing");
    }

    Blocks blocks;
    uint32_t bomInfo = blocks.add({});  // filled in below

    struct Leaf {
        uint32_t parent;
        std::string name;
        uint32_t info, file;
    };
    std::vector<Leaf> leaves;
    uint64_t totalSize = 0;
    for (auto* e : entries) {
        uint32_t rec = blocks.add(record(*e));
        uint32_t parent = e->path == "." ? 0 : ids.at(parentOf(e->path));
        std::string name = nameOf(e->path);
        std::string file;
        be32(file, parent);
        file += name;
        file += '\0';
        uint32_t fileBlock = blocks.add(std::move(file));
        std::string info;
        be32(info, ids.at(e->path));
        be32(info, rec);
        uint32_t infoBlock = blocks.add(std::move(info));
        leaves.push_back({parent, name, infoBlock, fileBlock});
        if (!e->directory) totalSize += e->size;
    }
    std::sort(leaves.begin(), leaves.end(), [](const Leaf& x, const Leaf& y) {
        return x.parent != y.parent ? x.parent < y.parent : x.name < y.name;
    });

    // Paths: the leaves, linked forward and backward, under a root node when there is more than one.
    uint32_t pathsTree = blocks.add({});
    size_t leafCount = (leaves.size() + kEntriesPerNode - 1) / kEntriesPerNode;
    if (leafCount > kEntriesPerNode) throw std::invalid_argument("Bom: too many paths");
    std::vector<uint32_t> leafBlocks;
    for (size_t k = 0; k < leafCount; ++k) leafBlocks.push_back(blocks.add({}));
    std::vector<std::pair<uint32_t, uint32_t>> rootEntries;
    for (size_t k = 0; k < leafCount; ++k) {
        std::vector<std::pair<uint32_t, uint32_t>> items;
        for (size_t i = k * kEntriesPerNode; i < std::min(leaves.size(), (k + 1) * kEntriesPerNode); ++i)
            items.emplace_back(leaves[i].info, leaves[i].file);
        uint32_t forward = k + 1 < leafCount ? leafBlocks[k + 1] : 0;
        uint32_t backward = k > 0 ? leafBlocks[k - 1] : 0;
        blocks.at(leafBlocks[k]) = node(true, items, forward, backward, kTreeBlockSize);
        rootEntries.emplace_back(leafBlocks[k], items.back().second);
    }
    uint32_t pathsTop = leafBlocks.front();
    if (leafCount > 1) pathsTop = blocks.add(node(false, rootEntries, 0, 0, kTreeBlockSize));
    blocks.at(pathsTree) = tree(pathsTop, kTreeBlockSize, uint32_t(leaves.size()));

    uint32_t hlLeaf = blocks.add(node(true, {}, 0, 0, kTreeBlockSize));
    uint32_t hlIndex = blocks.add(tree(hlLeaf, kTreeBlockSize, 0));
    uint32_t vLeaf = blocks.add(node(true, {}, 0, 0, kVIndexBlockSize));
    uint32_t vTree = blocks.add(tree(vLeaf, kVIndexBlockSize, 0));
    std::string vIndexData;
    be32(vIndexData, 1);
    be32(vIndexData, vTree);
    be32(vIndexData, 0);
    vIndexData += '\0';
    uint32_t vIndex = blocks.add(std::move(vIndexData));
    uint32_t sizeLeaf = blocks.add(node(true, {}, 0, 0, kTreeBlockSize));
    uint32_t size64 = blocks.add(tree(sizeLeaf, kTreeBlockSize, 0));

    // BomInfo: version, number of paths + 1, one entry with the bytes of the files.
    std::string info;
    be32(info, 1);
    be32(info, uint32_t(entries.size() + 1));
    be32(info, 1);
    be32(info, 0);
    be32(info, 0);
    be32(info, uint32_t(std::min<uint64_t>(totalSize, 0xFFFFFFFFull)));
    be32(info, 0);
    blocks.at(bomInfo) = std::move(info);

    // The file: header, blocks, variables, block index.
    std::string out(512, '\0');
    std::vector<std::pair<uint32_t, uint32_t>> index;
    index.emplace_back(0, 0);
    for (size_t i = 1; i < blocks.all().size(); ++i) {
        index.emplace_back(uint32_t(out.size()), uint32_t(blocks.all()[i].size()));
        out += blocks.all()[i];
    }
    uint32_t varsOffset = uint32_t(out.size());
    const std::pair<const char*, uint32_t> vars[] = {
        {"BomInfo", bomInfo}, {"Paths", pathsTree}, {"HLIndex", hlIndex}, {"VIndex", vIndex}, {"Size64", size64}};
    be32(out, uint32_t(std::size(vars)));
    for (auto& [name, block] : vars) {
        be32(out, block);
        out += char(uint8_t(std::char_traits<char>::length(name)));
        out += name;
    }
    uint32_t varsLength = uint32_t(out.size()) - varsOffset;
    uint32_t indexOffset = uint32_t(out.size());
    be32(out, uint32_t(index.size()));
    for (auto& [offset, length] : index) {
        be32(out, offset);
        be32(out, length);
    }
    be32(out, 0);                      // free list: no entries
    out.append(16, '\0');
    uint32_t indexLength = uint32_t(out.size()) - indexOffset;

    out.replace(0, 8, "BOMStore");
    putBe32(out, 8, 1);
    putBe32(out, 12, uint32_t(index.size() - 1));
    putBe32(out, 16, indexOffset);
    putBe32(out, 20, indexLength);
    putBe32(out, 24, varsOffset);
    putBe32(out, 28, varsLength);
    return out;
}

} // namespace kompou::pkg
