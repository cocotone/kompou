#include "dmg/Read.h"

#include "core/Bytes.h"
#include "core/Inflate.h"
#include "core/Xml.h"

#include <algorithm>
#include <cstring>
#include <filesystem>
#include <map>
#include <set>
#include <stdexcept>
#include <unordered_map>

namespace fs = std::filesystem;

namespace kompou::dmg {

namespace {

constexpr uint64_t kSector = 512;
constexpr uint64_t kPiece = 1 << 20;                       // of raw data that is passed on
constexpr uint64_t kMaxVolume = uint64_t(1) << 50;         // no overflow of byte offsets below it
constexpr uint64_t kMaxChunk = uint64_t(16) << 20;         // decompressed; hdiutil makes chunks of up to 1 MB
constexpr uint64_t kMaxStructure = uint64_t(64) << 20;     // the partition list, the catalog
constexpr size_t kMaxItems = 500000;                       // files and folders of a volume
constexpr uint64_t kMaxPaths = uint64_t(64) << 20;         // all paths together
constexpr int kMaxDepth = 100;                             // folders in folders
constexpr size_t kMaxDsStore = size_t(16) << 20;

uint64_t be(std::string_view data, uint64_t at, int size) { return bigEndianAt(data, at, size); }

/// `units` UTF-16 code units (big-endian) as UTF-8. Half of a surrogate pair becomes U+FFFD. `colon`: "/" becomes ":", the
/// character that HFS+ stores as "/".
std::string utf8At(std::string_view data, uint64_t at, uint64_t units, bool colon = false) {
    auto bytes = bytesAt(data, at, units * 2);
    auto unit = [&](size_t i) { return uint32_t(uint8_t(bytes[2 * i])) << 8 | uint8_t(bytes[2 * i + 1]); };
    std::string out;
    for (size_t i = 0; i < size_t(units); ++i) {
        uint32_t c = unit(i);
        if (c >= 0xD800 && c < 0xE000) {
            const uint32_t next = c < 0xDC00 && i + 1 < size_t(units) ? unit(i + 1) : 0;
            if (next >= 0xDC00 && next < 0xE000) {
                c = 0x10000 + ((c - 0xD800) << 10) + (next - 0xDC00);
                ++i;
            } else {
                c = 0xFFFD;
            }
        }
        appendUtf8(out, colon && c == '/' ? ':' : c);
    }
    return out;
}

/// The value after <key>name</key> in a <dict> of a property list, or null.
const xml::Node* plistValue(const xml::Node* dict, const char* name) {
    if (!dict || dict->name != "dict") return nullptr;
    for (size_t i = 0; i + 1 < dict->children.size(); ++i)
        if (dict->children[i].name == "key" && dict->children[i].text == name) return &dict->children[i + 1];
    return nullptr;
}

} // namespace

// ------------------------------------------------------------------ UDIF

std::string ImageReader::fileAt(uint64_t offset, uint64_t size) {
    if (offset > fileSize_ || size > fileSize_ - offset) throw std::runtime_error("the disk image ends early (truncated download?)");
    std::string bytes(size_t(size), '\0');
    in_.clear();
    in_.seekg(std::streamoff(offset));
    in_.read(bytes.data(), std::streamsize(size));
    if (uint64_t(in_.gcount()) != size) throw std::runtime_error("cannot read " + path_);
    return bytes;
}

ImageReader::ImageReader(const std::string& path) : path_(path), in_(fs::u8path(path), std::ios::binary) {
    if (!in_) throw std::runtime_error("cannot read " + path);
    in_.seekg(0, std::ios::end);
    fileSize_ = uint64_t(in_.tellg());
    if (fileSize_ < kSector) throw std::runtime_error("not a disk image");
    const std::string head = fileAt(0, 8);
    if (head == "encrcdsa") throw std::runtime_error("the disk image is encrypted");
    const std::string koly = fileAt(fileSize_ - kSector, kSector);
    if (koly.compare(0, 4, "koly") != 0) {
        if (koly.find("cdsaencr") != std::string::npos) throw std::runtime_error("the disk image is encrypted");
        throw std::runtime_error("not a UDIF disk image (.dmg)");
    }
    const uint64_t dataFork = be(koly, 24, 8), plistOffset = be(koly, 216, 8), plistLength = be(koly, 224, 8);
    if (plistLength == 0 || plistLength > kMaxStructure) throw std::runtime_error("the disk image has no list of its partitions");
    const xml::Node plist = xml::parse(fileAt(plistOffset, plistLength));
    const xml::Node* partitions = plistValue(plistValue(plist.child("dict"), "resource-fork"), "blkx");
    if (!partitions || partitions->name != "array") throw std::runtime_error("the disk image has no list of its partitions");
    // The partition of the volume: the one that says so, or the only one. hdiutil leaves Name empty and puts the name, in the
    // language of the Mac, into CFName.
    const xml::Node* chosen = nullptr;
    bool apfs = false;
    for (auto& partition : partitions->children) {
        std::string names;
        for (auto* key : {"Name", "CFName"})
            if (auto* name = plistValue(&partition, key)) names += name->text + "\n";
        if (names.find("Apple_APFS") != std::string::npos) apfs = true;
        if (names.find("Apple_HFS") == std::string::npos) continue;
        if (chosen) throw std::runtime_error("the disk image has more than one volume");
        chosen = &partition;
    }
    if (!chosen && apfs) throw std::runtime_error("the volume of the disk image is APFS, which Kompou does not read (only Mac OS Extended)");
    if (!chosen && partitions->children.size() == 1) chosen = &partitions->children[0];
    if (!chosen) throw std::runtime_error("the disk image has no Mac OS Extended volume");

    const xml::Node* data = plistValue(chosen, "Data");
    const std::string table = data ? base64Decode(data->text) : std::string();
    if (table.compare(0, 4, "mish") != 0) throw std::runtime_error("a damaged list of chunks");
    const uint64_t sectors = be(table, 16, 8), dataOffset = be(table, 24, 8), count = be(table, 200, 4);
    if (sectors > kMaxVolume / kSector || dataFork > fileSize_ || dataOffset > fileSize_) throw std::runtime_error("a damaged list of chunks");
    size_ = sectors * kSector;
    for (uint64_t i = 0; i < count; ++i) {
        const std::string_view row = bytesAt(table, 204 + i * 40, 40);
        const uint64_t type = be(row, 0, 4), sector = be(row, 8, 8), rowSectors = be(row, 16, 8), offset = be(row, 24, 8);
        if (type == 0xFFFFFFFF) break;                              // the end
        if (type == 0x7FFFFFFE || rowSectors == 0) continue;        // a comment
        if (sector > sectors || rowSectors > sectors - sector) throw std::runtime_error("a chunk beyond the end of the volume");
        if (type == 0 || type == 2) continue;                       // zeros
        Chunk c;
        c.start = sector * kSector;
        c.size = rowSectors * kSector;
        c.length = be(row, 32, 8);
        c.zlib = type == 0x80000005;
        if (!c.zlib && type != 1) {
            const char* kind = type == 0x80000004 ? "ADC" : type == 0x80000006 ? "bzip2" : type == 0x80000007 ? "LZFSE"
                               : type == 0x80000008 ? "LZMA" : "an unknown method";
            throw std::runtime_error(std::string("the disk image is compressed with ") + kind +
                                     ", which Kompou does not read (only zlib: the UDZO format)");
        }
        if (offset > fileSize_ || c.length > fileSize_) throw std::runtime_error("the disk image ends early (truncated download?)");
        c.offset = dataFork + dataOffset + offset;  // of three numbers up to the size of the file: no overflow
        if (c.offset > fileSize_ || c.length > fileSize_ - c.offset) throw std::runtime_error("the disk image ends early (truncated download?)");
        if (c.zlib ? c.size > kMaxChunk || c.length > 2 * kMaxChunk : c.length < c.size) throw std::runtime_error("a damaged list of chunks");
        chunks_.push_back(c);
    }
    std::sort(chunks_.begin(), chunks_.end(), [](const Chunk& a, const Chunk& b) { return a.start < b.start; });
    for (size_t i = 1; i < chunks_.size(); ++i)
        if (chunks_[i].start - chunks_[i - 1].start < chunks_[i - 1].size) throw std::runtime_error("two chunks of the disk image overlap");
}

void ImageReader::load(size_t chunk) {
    if (loaded_ == chunk) return;
    loaded_ = SIZE_MAX;
    data_.clear();
    const Chunk& c = chunks_[chunk];
    Inflater inflater(Inflater::Format::Zlib, [&](const char* p, size_t n) {
        if (n > c.size - data_.size()) throw std::runtime_error("a chunk of the disk image is larger than it says");
        data_.append(p, n);
    });
    const std::string bytes = fileAt(c.offset, c.length);
    inflater.write(bytes.data(), bytes.size());
    inflater.finish();
    if (data_.size() != c.size) throw std::runtime_error("a chunk of the disk image is smaller than it says");
    loaded_ = chunk;
}

void ImageReader::read(uint64_t offset, uint64_t size, const Sink& sink) {
    if (offset > size_ || size > size_ - offset) throw std::runtime_error("the volume ends early");
    // The first chunk that ends after `offset`.
    size_t i = size_t(std::upper_bound(chunks_.begin(), chunks_.end(), offset, [](uint64_t at, const Chunk& c) { return at < c.start; }) -
                      chunks_.begin());
    if (i > 0 && offset - chunks_[i - 1].start < chunks_[i - 1].size) --i;
    static const std::string zeros(size_t(kPiece), '\0');
    while (size > 0) {
        uint64_t n = 0;
        if (i == chunks_.size() || offset < chunks_[i].start) {
            n = std::min({size, kPiece, i == chunks_.size() ? size : chunks_[i].start - offset});
            sink(zeros.data(), size_t(n));
        } else {
            const Chunk& c = chunks_[i];
            const uint64_t at = offset - c.start;
            n = std::min(size, c.size - at);
            if (c.zlib) {
                load(i);
                sink(data_.data() + at, size_t(n));
            } else {
                n = std::min(n, kPiece);
                const std::string bytes = fileAt(c.offset + at, n);
                sink(bytes.data(), bytes.size());
            }
            if (at + n == c.size) ++i;
        }
        offset += n;
        size -= n;
    }
}

std::string ImageReader::read(uint64_t offset, uint64_t size) {
    if (size > kMaxStructure) throw std::runtime_error("a structure of the volume is too large");
    std::string out;
    read(offset, size, [&](const char* p, size_t n) { out.append(p, n); });
    return out;
}

// ------------------------------------------------------------------ HFS+

namespace {

/// Takes the size and the pieces of the fork at `at` over into `f`, or says in `f.refusal` why it cannot be read.
void takeFork(std::string_view data, uint64_t at, uint32_t blockSize, VolumeFile& f) {
    f.size = be(data, at, 8);
    const uint64_t total = be(data, at + 12, 4);
    uint64_t blocks = 0;
    for (uint64_t i = 0; i < 8; ++i) {
        const uint64_t start = be(data, at + 16 + 8 * i, 4), count = be(data, at + 20 + 8 * i, 4);
        if (!count) break;
        f.extents.push_back({start, count});
        blocks += count;
    }
    // The other pieces of such a file are in the extents overflow file.
    if (blocks < total) f.refusal = "the file is in more than eight pieces, which Kompou does not read";
    else if (f.size > blocks * blockSize) f.refusal = "the file is shorter than the volume says";
}

struct CatalogItem {
    uint32_t parent = 0;
    std::string name;
    VolumeFile file;
};

/// A record of a leaf node of the catalog: its item, by its id. Records of other kinds (threads) are left out.
void takeRecord(std::string_view node, uint64_t at, uint32_t blockSize, std::unordered_map<uint32_t, CatalogItem>& items) {
    const uint64_t keyLength = be(node, at, 2), nameLength = be(node, at + 6, 2);
    const std::string_view record = node.substr(size_t(std::min<uint64_t>(at + 2 + keyLength, node.size())));
    const uint64_t type = be(record, 0, 2);
    if (type != 1 && type != 2) return;
    if (nameLength > 255) throw std::runtime_error("a damaged catalog of the volume (a name)");
    CatalogItem item;
    item.parent = uint32_t(be(node, at + 2, 4));
    item.name = utf8At(node, at + 8, nameLength, true);
    item.file.mode = uint32_t(be(record, 42, 2)) & 07777;
    item.file.directory = type == 1;
    if (type == 2) {
        const std::string_view kind = bytesAt(record, 48, 8);  // the Finder's type and creator
        item.file.link = kind == "slnkrhap";
        takeFork(record, 88, blockSize, item.file);
        if (kind == "hlnkhfs+") item.file.refusal = "the file is a hard link, which Kompou does not read";
        else if (be(record, 41, 1) & 0x20) item.file.refusal = "the file is compressed by the file system, which Kompou does not read";
    }
    if (!items.emplace(uint32_t(be(record, 8, 4)), std::move(item)).second) throw std::runtime_error("a damaged catalog of the volume (an id twice)");
    if (items.size() > kMaxItems) throw std::runtime_error("the volume has too many files");
}

} // namespace

Volume readHfs(ImageReader& image) {
    if (image.size() < 1536) throw std::runtime_error("the volume is not Mac OS Extended (HFS+)");
    const std::string head = image.read(0, 1536);
    if (head.compare(32, 4, "NXSB") == 0) throw std::runtime_error("the volume is APFS, which Kompou does not read (only Mac OS Extended)");
    const std::string_view header = std::string_view(head).substr(1024);
    const std::string_view signature = header.substr(0, 2);
    if (signature != "H+" && signature != "HX") throw std::runtime_error("the volume is not Mac OS Extended (HFS+)");
    Volume v;
    v.blockSize = uint32_t(be(header, 40, 4));
    if (v.blockSize < 512 || v.blockSize > (1u << 20) || (v.blockSize & (v.blockSize - 1))) throw std::runtime_error("a damaged header of the volume");

    VolumeFile catalogFile;
    takeFork(header, 272, v.blockSize, catalogFile);
    if (catalogFile.size > kMaxStructure) throw std::runtime_error("the catalog of the volume is too large");
    std::string catalog;
    readFile(image, v, catalogFile, [&](const char* p, size_t n) { catalog.append(p, n); });

    // The leaf nodes of the B-tree, one after the other.
    const uint64_t nodeSize = be(catalog, 32, 2);
    if (nodeSize < 512 || catalog.size() % nodeSize) throw std::runtime_error("a damaged catalog of the volume");
    const uint64_t nodes = catalog.size() / nodeSize;
    std::unordered_map<uint32_t, CatalogItem> items;
    uint64_t visited = 0;
    for (uint64_t number = be(catalog, 24, 4); number;) {
        if (number >= nodes || ++visited > nodes) throw std::runtime_error("a damaged catalog of the volume (a loop)");
        const std::string_view node = bytesAt(catalog, number * nodeSize, nodeSize);
        if (be(node, 8, 1) != 0xFF) throw std::runtime_error("a damaged catalog of the volume (not a leaf)");
        const uint64_t records = be(node, 10, 2);
        if (records * 2 > nodeSize) throw std::runtime_error("a damaged catalog of the volume");
        for (uint64_t r = 1; r <= records; ++r) takeRecord(node, be(node, nodeSize - 2 * r, 2), v.blockSize, items);
        number = be(node, 0, 4);
    }

    uint64_t paths = 0;
    for (auto& [id, item] : items) {
        // From the item up to the root folder, whose parent is 1 and whose name is that of the volume.
        std::vector<const std::string*> names;
        const CatalogItem* i = &item;
        while (i->parent != 1) {
            names.push_back(&i->name);
            auto up = items.find(i->parent);
            if (up == items.end() || !up->second.file.directory || names.size() > size_t(kMaxDepth))
                throw std::runtime_error("a damaged catalog of the volume (a file without its folder)");
            i = &up->second;
        }
        if (names.empty()) {
            v.name = item.name;
            continue;
        }
        // HFS+ keeps files of its own in folders with control characters in their names; "Icon\r" is the Finder's.
        std::string path;
        bool own = false;
        for (auto name = names.rbegin(); name != names.rend(); ++name) {
            if ((*name)->empty() || **name == "." || **name == "..") throw std::runtime_error("a file of the volume has a bad name");
            own = own || std::any_of((*name)->begin(), (*name)->end(), [](char c) { return uint8_t(c) < 0x20; });
            if (!path.empty()) path += '/';
            path += **name;
        }
        if (own) continue;
        paths += path.size();
        if (paths > kMaxPaths) throw std::runtime_error("the paths of the volume are too long together");
        item.file.path = std::move(path);
        v.files.push_back(item.file);
    }
    std::sort(v.files.begin(), v.files.end(), [](const VolumeFile& a, const VolumeFile& b) { return a.path < b.path; });
    for (size_t i = 1; i < v.files.size(); ++i)
        if (v.files[i].path == v.files[i - 1].path) throw std::runtime_error("the volume has " + v.files[i].path + " twice");
    return v;
}

void readFile(ImageReader& image, const Volume& volume, const VolumeFile& file, const Sink& sink) {
    if (!file.refusal.empty()) throw std::runtime_error(file.path + ": " + file.refusal);
    uint64_t left = file.size;
    for (auto& [start, count] : file.extents) {
        const uint64_t n = std::min(left, count * volume.blockSize);
        image.read(start * volume.blockSize, n, sink);
        left -= n;
    }
}

// ------------------------------------------------------------------ .DS_Store

namespace {

/// A binary property list with a dictionary at the top.
class BinaryPlist {
public:
    explicit BinaryPlist(std::string_view bytes) : b_(bytes) {
        if (b_.size() < 40 || b_.substr(0, 8) != "bplist00") throw std::runtime_error("not a binary property list");
        const std::string_view trailer = b_.substr(b_.size() - 32);
        offsetSize_ = int(be(trailer, 6, 1));
        refSize_ = int(be(trailer, 7, 1));
        count_ = be(trailer, 8, 8);
        table_ = be(trailer, 24, 8);
        if (offsetSize_ < 1 || offsetSize_ > 8 || refSize_ < 1 || refSize_ > 8 || count_ > b_.size() || table_ > b_.size()) damaged();
        const uint64_t at = offsetOf(be(trailer, 16, 8));
        if (be(b_, at, 1) >> 4 != 0xD) damaged();
        const auto [items, start] = sized(at);
        if (items > 1000) damaged();
        for (uint64_t i = 0; i < items; ++i)
            values_[text(be(b_, start + i * uint64_t(refSize_), refSize_))] = be(b_, start + (items + i) * uint64_t(refSize_), refSize_);
    }

    /// The text of the string `key`, or "".
    std::string text(const char* key) const {
        auto it = values_.find(key);
        return it == values_.end() ? std::string() : text(it->second);
    }
    /// The number `key`, or 0.
    double number(const char* key) const {
        auto it = values_.find(key);
        if (it == values_.end()) return 0;
        const uint64_t at = offsetOf(it->second), marker = be(b_, at, 1);
        if (marker == 0x23) {
            const uint64_t bits = be(b_, at + 1, 8);
            double v = 0;
            std::memcpy(&v, &bits, sizeof v);
            return v;
        }
        if (marker == 0x22) {
            const uint32_t bits = uint32_t(be(b_, at + 1, 4));
            float v = 0;
            std::memcpy(&v, &bits, sizeof v);
            return v;
        }
        return marker >= 0x10 && marker <= 0x13 ? double(int64_t(be(b_, at + 1, 1 << (marker & 3)))) : 0;
    }

private:
    [[noreturn]] static void damaged() { throw std::runtime_error("a damaged property list"); }
    uint64_t offsetOf(uint64_t object) const {
        if (object >= count_) damaged();
        return be(b_, table_ + object * uint64_t(offsetSize_), offsetSize_);
    }
    /// The number of items of the object at `at`, and where they start.
    std::pair<uint64_t, uint64_t> sized(uint64_t at) const {
        const uint64_t low = be(b_, at, 1) & 0x0F;
        if (low != 0x0F) return {low, at + 1};
        const uint64_t marker = be(b_, at + 1, 1);
        if (marker < 0x10 || marker > 0x13) damaged();
        const int size = 1 << (marker & 3);
        const uint64_t items = be(b_, at + 2, size);
        if (items > b_.size()) damaged();
        return {items, at + 2 + uint64_t(size)};
    }
    std::string text(uint64_t object) const {
        const uint64_t at = offsetOf(object), kind = be(b_, at, 1) >> 4;
        if (kind != 5 && kind != 6) return {};
        const auto [length, start] = sized(at);
        if (length > 1000) return {};
        return kind == 5 ? std::string(bytesAt(b_, start, length)) : utf8At(b_, start, length);
    }

    std::string_view b_;
    int offsetSize_ = 0, refSize_ = 0;
    uint64_t count_ = 0, table_ = 0;
    std::map<std::string, uint64_t> values_;  // the objects of the dictionary
};

/// `v` as a size in points: 0 when no window or icon has it.
int points(double v) { return v >= 1 && v <= 100000 ? int(v + 0.5) : 0; }

/// The size in "{{x, y}, {width, height}}".
void takeBounds(const std::string& text, FinderSettings& s) {
    std::vector<double> numbers;
    for (size_t i = 0; i < text.size() && numbers.size() <= 4;) {
        const bool negative = text[i] == '-';
        size_t end = negative ? i + 1 : i;
        double v = 0;
        const size_t digits = end;
        for (; end < text.size() && text[end] >= '0' && text[end] <= '9'; ++end) v = v * 10 + (text[end] - '0');
        if (end == digits) {
            ++i;
            continue;
        }
        numbers.push_back(negative ? -v : v);
        i = end;
        if (i < text.size() && text[i] == '.')  // a fraction is left out
            for (++i; i < text.size() && text[i] >= '0' && text[i] <= '9';) ++i;
    }
    if (numbers.size() != 4 || !points(numbers[2]) || !points(numbers[3])) return;
    s.width = points(numbers[2]);
    s.height = points(numbers[3]);
}

class DsStoreReader {
public:
    explicit DsStoreReader(std::string_view file) {
        if (file.size() < 36 || file.size() > kMaxDsStore || file.substr(4, 4) != "Bud1") throw std::runtime_error("not a .DS_Store file");
        b_ = file.substr(4);  // offsets count from here
        const std::string_view info = bytesAt(b_, be(b_, 4, 4), be(b_, 8, 4));
        const uint64_t count = be(info, 0, 4);
        bytesAt(info, 8, count * 4);
        for (uint64_t i = 0; i < count; ++i) blocks_.push_back(uint32_t(be(info, 8 + 4 * i, 4)));
        uint64_t at = 8 + 4 * ((count + 255) / 256 * 256);  // the addresses are padded to 256
        const uint64_t names = be(info, at, 4);
        at += 4;
        for (uint64_t i = 0; i < names; ++i) {
            const uint64_t length = be(info, at, 1);
            const std::string_view name = bytesAt(info, at + 1, length);
            const uint64_t block = be(info, at + 1 + length, 4);
            at += 1 + length + 4;
            if (name == "DSDB") {
                node(be(blockAt(block), 0, 4), 0);
                return;
            }
        }
        throw std::runtime_error("a .DS_Store without records");
    }
    FinderSettings settings;

private:
    [[noreturn]] static void damaged() { throw std::runtime_error("a damaged .DS_Store"); }
    std::string_view blockAt(uint64_t id) const {
        if (id >= blocks_.size()) damaged();
        const uint32_t address = blocks_[size_t(id)];
        return bytesAt(b_, address & ~0x1Fu, uint64_t(1) << (address & 0x1F));
    }

    void node(uint64_t id, int depth) {
        if (depth > 32 || !visited_.insert(id).second) damaged();  // a block that is there twice could be read endlessly
        const std::string_view n = blockAt(id);
        const uint64_t last = be(n, 0, 4), records = be(n, 4, 4);
        uint64_t at = 8;
        for (uint64_t r = 0; r < records; ++r) {
            if (last) {
                node(be(n, at, 4), depth + 1);
                at += 4;
            }
            const uint64_t nameLength = be(n, at, 4);
            const std::string_view name = bytesAt(n, at + 4, nameLength * 2);
            at += 4 + nameLength * 2;
            const std::string_view code = bytesAt(n, at, 4), type = bytesAt(n, at + 4, 4);
            at += 8;
            uint64_t size = 0;
            if (type == "bool") size = 1;
            else if (type == "long" || type == "shor" || type == "type") size = 4;
            else if (type == "comp" || type == "dutc") size = 8;
            else if (type == "blob") size = 4 + be(n, at, 4);
            else if (type == "ustr") size = 4 + 2 * be(n, at, 4);
            else damaged();
            const std::string_view value = bytesAt(n, at, size);
            at += size;
            if (name != std::string_view("\0.", 2) || type != "blob") continue;  // the root folder itself
            if (code == "bwsp") takeBounds(BinaryPlist(value.substr(4)).text("WindowBounds"), settings);
            else if (code == "icvp") settings.iconSize = points(BinaryPlist(value.substr(4)).number("iconSize"));
        }
        if (last) node(last, depth + 1);
    }

    std::string_view b_;
    std::vector<uint32_t> blocks_;  // their addresses
    std::set<uint64_t> visited_;
};

} // namespace

FinderSettings readDsStore(const std::string& bytes) { return DsStoreReader(bytes).settings; }

} // namespace kompou::dmg
