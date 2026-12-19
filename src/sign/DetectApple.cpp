// Apple's code signatures, read from the files (sign/Detect.h): Mach-O files, bundles and .pkg archives.
#include "sign/Detect.h"

#if KOMPOU_MACOS_TARGETS
#include "core/Compress.h"
#endif
#include "core/Text.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <optional>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::sign {

namespace {

std::string readAt(std::ifstream& f, uint64_t offset, size_t size) {
    std::string out(size, '\0');
    f.clear();
    f.seekg(std::streamoff(offset));
    if (!f) return {};
    f.read(out.data(), std::streamsize(size));
    out.resize(size_t(f.gcount()));
    return out;
}

uint32_t be32(const std::string& b, size_t o) {
    if (o + 4 > b.size()) return 0;
    return uint32_t(uint8_t(b[o])) << 24 | uint32_t(uint8_t(b[o + 1])) << 16 | uint32_t(uint8_t(b[o + 2])) << 8 | uint8_t(b[o + 3]);
}
uint64_t be64(const std::string& b, size_t o) { return uint64_t(be32(b, o)) << 32 | be32(b, o + 4); }
uint32_t le32(const std::string& b, size_t o) {
    if (o + 4 > b.size()) return 0;
    return uint32_t(uint8_t(b[o])) | uint32_t(uint8_t(b[o + 1])) << 8 | uint32_t(uint8_t(b[o + 2])) << 16 | uint32_t(uint8_t(b[o + 3])) << 24;
}

constexpr uint32_t kLcCodeSignature = 0x1D;
constexpr uint32_t kSuperBlobMagic = 0xFADE0CC0;
constexpr uint32_t kBlobWrapperMagic = 0xFADE0B01;
constexpr uint32_t kCmsSlot = 0x10000;
constexpr uint32_t kEntitlementsMagic = 0xFADE7171;
constexpr uint32_t kEntitlementsSlot = 5;

/// The kind of an embedded code signature (a SuperBlob): Certificate when its CMS slot holds a signature,
/// AdHoc when the slot is empty or missing.
AppleSignature superBlobSignature(const std::string& blob) {
    if (blob.size() < 12 || be32(blob, 0) != kSuperBlobMagic) return AppleSignature::None;
    uint32_t count = be32(blob, 8);
    for (uint32_t k = 0; k < count && 12 + 8 * (k + 1) <= blob.size(); ++k) {
        uint32_t type = be32(blob, 12 + 8 * k), offset = be32(blob, 16 + 8 * k);
        if (type != kCmsSlot || size_t(offset) + 8 > blob.size()) continue;
        // An empty wrapper (8 bytes) is what ad hoc signatures carry.
        if (be32(blob, offset) == kBlobWrapperMagic && be32(blob, offset + 4) > 8) return AppleSignature::Certificate;
    }
    return AppleSignature::AdHoc;
}

/// The keys of the entitlements in an embedded code signature, which holds them as an XML property list.
std::set<std::string> superBlobEntitlements(const std::string& blob) {
    std::set<std::string> keys;
    if (blob.size() < 12 || be32(blob, 0) != kSuperBlobMagic) return keys;
    uint32_t count = be32(blob, 8);
    for (uint32_t k = 0; k < count && 12 + 8 * (size_t(k) + 1) <= blob.size(); ++k) {
        size_t offset = be32(blob, 16 + 8 * size_t(k));
        if (be32(blob, 12 + 8 * size_t(k)) != kEntitlementsSlot || offset + 8 > blob.size()) continue;
        size_t length = be32(blob, offset + 4);
        if (be32(blob, offset) != kEntitlementsMagic || length < 8 || length > blob.size() - offset) continue;
        const std::string plist = blob.substr(offset + 8, length - 8);
        for (size_t p = plist.find("<key>"); p != std::string::npos; p = plist.find("<key>", p)) {
            p += 5;
            size_t end = plist.find("</key>", p);
            if (end == std::string::npos) break;
            keys.insert(plist.substr(p, end - p));
        }
    }
    return keys;
}

struct Slice {
    AppleSignature signature = AppleSignature::None;
    std::set<std::string> entitlements;
};

/// The signature of one thin Mach-O at `base`; nullopt when it is not a Mach-O.
std::optional<Slice> sliceSignature(std::ifstream& f, uint64_t base, uint64_t size) {
    std::string h = readAt(f, base, 32);
    if (h.size() < 28) return std::nullopt;
    uint32_t magic = be32(h, 0);
    bool little = magic == 0xCFFAEDFE || magic == 0xCEFAEDFE;
    bool is64 = magic == 0xFEEDFACF || magic == 0xCFFAEDFE;
    if (!little && magic != 0xFEEDFACE && magic != 0xFEEDFACF) return std::nullopt;
    auto rd = [&](const std::string& b, size_t o) { return little ? le32(b, o) : be32(b, o); };
    uint32_t ncmds = rd(h, 16), sizeofcmds = rd(h, 20);
    size_t headerSize = is64 ? 32 : 28;
    if (sizeofcmds > 16 * 1024 * 1024 || uint64_t(headerSize) + sizeofcmds > size) return std::nullopt;
    std::string cmds = readAt(f, base + headerSize, sizeofcmds);
    size_t p = 0;
    for (uint32_t i = 0; i < ncmds && p + 8 <= cmds.size(); ++i) {
        uint32_t cmd = rd(cmds, p), cmdsize = rd(cmds, p + 4);
        if (cmdsize < 8 || p + cmdsize > cmds.size()) return std::nullopt;
        if (cmd == kLcCodeSignature && cmdsize >= 16) {
            uint32_t dataoff = rd(cmds, p + 8), datasize = rd(cmds, p + 12);
            if (uint64_t(dataoff) + datasize > size || datasize < 12) return Slice{};
            // The blobs are big-endian whatever the order of the Mach-O.
            std::string blob = readAt(f, base + dataoff, datasize);
            return Slice{superBlobSignature(blob), superBlobEntitlements(blob)};
        }
        p += cmdsize;
    }
    return Slice{};
}

std::string readText(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::stringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

} // namespace

bool isAppleKind(Kind k) { return k == Kind::MachO || k == Kind::Bundle || k == Kind::Pkg || k == Kind::Dmg; }

MachOInfo inspectMachO(const std::string& path) {
    MachOInfo info;
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return info;
    std::error_code ec;
    uint64_t total = fs::file_size(fs::u8path(path), ec);
    if (ec) return info;
    std::string h = readAt(f, 0, 8);
    uint32_t magic = be32(h, 0);
    std::vector<std::pair<uint64_t, uint64_t>> slices;  // offset, size
    if (magic == 0xCAFEBABE || magic == 0xCAFEBABF) {
        uint32_t n = be32(h, 4);
        if (n == 0 || n >= 20) return info;  // a Java class file: its version, not a number of slices
        bool fat64 = magic == 0xCAFEBABF;
        size_t entry = fat64 ? 32 : 20;
        std::string table = readAt(f, 8, n * entry);
        if (table.size() < n * entry) return info;
        for (uint32_t i = 0; i < n; ++i) {
            size_t o = i * entry;
            uint64_t offset = fat64 ? be64(table, o + 8) : be32(table, o + 8);
            uint64_t size = fat64 ? be64(table, o + 16) : be32(table, o + 12);
            if (offset + size > total) return info;
            slices.push_back({offset, size});
        }
    } else {
        slices.push_back({0, total});
    }
    AppleSignature weakest = AppleSignature::Certificate;
    std::set<std::string> entitlements;
    for (auto& [offset, size] : slices) {
        auto s = sliceSignature(f, offset, size);
        if (!s) return info;
        if (int(s->signature) < int(weakest)) weakest = s->signature;
        entitlements.merge(s->entitlements);
    }
    info.isMachO = true;
    info.slices = slices.size();
    info.signature = weakest;
    info.entitlements = std::move(entitlements);
    return info;
}

std::map<std::string, std::set<std::string>> entitlementsOf(const std::string& path, Kind kind) {
    std::map<std::string, std::set<std::string>> out;
    auto add = [&](const fs::path& file, const std::string& rel) {
        auto keys = inspectMachO(file.u8string()).entitlements;
        if (!keys.empty()) out[rel] = std::move(keys);
    };
    auto root = fs::u8path(path);
    if (kind == Kind::MachO) add(root, {});
    if (kind != Kind::Bundle) return out;
    std::error_code ec;
    for (auto it = fs::recursive_directory_iterator(root, ec); !ec && it != fs::recursive_directory_iterator(); it.increment(ec))
        if (!it->is_symlink(ec) && it->is_regular_file(ec)) add(it->path(), it->path().lexically_relative(root).generic_u8string());
    return out;
}

std::string bundleExecutable(const std::string& plist, const std::vector<std::string>& files) {
    // <key>CFBundleExecutable</key> <string>Name</string> (an XML property list; a binary one is not read).
    auto k = plist.find("<key>CFBundleExecutable</key>");
    if (k != std::string::npos) {
        auto s = plist.find("<string>", k);
        auto e = plist.find("</string>", s == std::string::npos ? k : s);
        if (s != std::string::npos && e != std::string::npos) {
            std::string name = plist.substr(s + 8, e - s - 8);
            name.erase(0, name.find_first_not_of(" \t\r\n"));
            name.erase(name.find_last_not_of(" \t\r\n") + 1);
            std::string rel = "Contents/MacOS/" + name;
            if (!name.empty() && std::find(files.begin(), files.end(), rel) != files.end()) return rel;
        }
    }
    std::vector<std::string> inMacOS;
    for (auto& f : files)
        if (startsWith(f, "Contents/MacOS/") && f.find('/', 15) == std::string::npos) inMacOS.push_back(f);
    return inMacOS.size() == 1 ? inMacOS[0] : std::string();
}

AppleSignature bundleSignature(const std::string& dir) {
    auto root = fs::u8path(dir);
    std::error_code ec;
    if (!fs::is_regular_file(root / "Contents" / "_CodeSignature" / "CodeResources", ec)) return AppleSignature::None;
    std::vector<std::string> files;
    for (auto it = fs::recursive_directory_iterator(root / "Contents" / "MacOS", ec); !ec && it != fs::recursive_directory_iterator();
         it.increment(ec))
        if (it->is_regular_file(ec)) files.push_back(it->path().lexically_relative(root).generic_u8string());
    std::string exe = bundleExecutable(readText(root / "Contents" / "Info.plist"), files);
    if (exe.empty()) return AppleSignature::AdHoc;
    auto info = inspectMachO((root / fs::u8path(exe)).u8string());
    return info.isMachO ? info.signature : AppleSignature::None;
}

bool pkgHasSignature(const std::string& path) {
#if !KOMPOU_MACOS_TARGETS
    // The table of contents is zlib-compressed, and miniz is built only for the macOS targets
    // (KOMPOU_MACOS_TARGETS). Without them kompou neither writes nor signs a .pkg (sign/MacStage), and a staging
    // folder made for a .pkg is refused (kompou build --target pkg, KOMPOU0005), so nothing asks this.
    (void)path;
    return false;
#else
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return false;
    std::string h = readAt(f, 0, 28);
    if (h.size() < 28 || h.compare(0, 4, "xar!") != 0) return false;
    uint32_t headerSize = be32(h, 4) >> 16;
    uint64_t compressed = be64(h, 8);
    if (compressed == 0 || compressed > 64 * 1024 * 1024) return false;
    auto toc = zlibDecompress(readAt(f, headerSize, size_t(compressed)));
    if (!toc) return false;
    return toc->find("<signature ") != std::string::npos || toc->find("<x-signature") != std::string::npos;
#endif
}

AppleSignature dmgSignature(const std::string& path) {
    std::ifstream f(fs::u8path(path), std::ios::binary);
    if (!f) return AppleSignature::None;
    f.seekg(0, std::ios::end);
    uint64_t size = uint64_t(f.tellg());
    if (size < 512) return AppleSignature::None;
    std::string koly = readAt(f, size - 512, 512);
    if (koly.compare(0, 4, "koly") != 0) return AppleSignature::None;
    // The code signature of a disk image: its offset and size in the koly trailer (otherwise reserved).
    uint64_t offset = be64(koly, 296), length = be64(koly, 304);
    if (length < 12 || length > 16 * 1024 * 1024 || offset + length > size - 512) return AppleSignature::None;
    return superBlobSignature(readAt(f, offset, size_t(length)));
}

} // namespace kompou::sign
