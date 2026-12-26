#include "pkg/Read.h"

#include "core/Inflate.h"
#include "core/Text.h"

#include <algorithm>
#include <memory>
#include <stdexcept>

namespace kompou::pkg {

namespace {

constexpr uint64_t kMaxSmallFiles = uint64_t(256) << 20;  // Distribution, Resources/ and PackageInfo together
constexpr uint64_t kMaxScripts = uint64_t(64) << 20;
constexpr uint64_t kItemCost = 512;  // the memory of an item of an archive, besides its data

/// Passes an archive on to `cpio`, decompressed when it is a gzip member. The first bytes say which it is.
class Unpacker {
public:
    explicit Unpacker(CpioReader& cpio) : cpio_(cpio) {}

    void write(const char* p, size_t n) {
        if (decided_) return pass(p, n);
        head_.append(p, n);
        if (head_.size() >= 6) decide();
    }

    void finish() {
        if (!decided_) decide();
        if (gzip_) {
            gzip_->finish();
            if (gzip_->trailing()) throw std::runtime_error("data after the end of the compressed archive");
        }
        cpio_.finish();
    }

private:
    void decide() {
        decided_ = true;
        if (startsWith(head_, "\x1f\x8b")) {
            gzip_ = std::make_unique<Inflater>(Inflater::Format::Gzip, [this](const char* p, size_t n) { cpio_.write(p, n); });
        } else if (startsWith(head_, "pbzx")) {
            throw std::runtime_error("the archive is compressed with pbzx (LZMA), as in Apple's packages and those of `pkgbuild --compression latest`, which Kompou does not read");
        } else if (startsWith(head_, "BZh")) {
            throw std::runtime_error("the archive is compressed with bzip2, which Kompou does not read");
        } else if (startsWith(head_, "\xFD" "7zXZ")) {
            throw std::runtime_error("the archive is compressed with xz, which Kompou does not read");
        } else if (!startsWith(head_, "0707")) {
            throw std::runtime_error("not a cpio archive");
        }
        pass(head_.data(), head_.size());
        head_.clear();
    }
    void pass(const char* p, size_t n) {
        if (gzip_) gzip_->write(p, n);
        else cpio_.write(p, n);
    }

    CpioReader& cpio_;
    bool decided_ = false;
    std::string head_;
    std::unique_ptr<Inflater> gzip_;
};

} // namespace

PackageArchive readPackage(const std::string& path) {
    PackageArchive p;
    p.xar = readXar(path);
    // Many entries can share the same data, and data of any length can extract to nothing: both sizes count.
    uint64_t left = kMaxSmallFiles;
    auto read = [&](const XarEntry& e) {
        const uint64_t cost = std::max(e.length, e.size);
        if (cost > left) throw std::runtime_error("the texts and pictures of the package are larger than 256 MB together");
        left -= cost;
        return readXarData(p.xar, e, e.size);
    };
    auto component = [&](const std::string& name, const XarEntry& info) {
        const std::string folder = name.empty() ? "" : name + "/";
        ComponentFolder c;
        c.name = name;
        c.packageInfo = read(info);
        c.payload = p.xar.find(folder + "Payload");
        c.scripts = p.xar.find(folder + "Scripts");
        c.bom = p.xar.find(folder + "Bom");
        p.components.push_back(std::move(c));
    };
    if (auto* distribution = p.xar.find("Distribution")) {
        p.distribution = read(*distribution);
    } else if (auto* info = p.xar.find("PackageInfo")) {
        p.productArchive = false;
        component("", *info);
        return p;
    } else {
        throw std::runtime_error("neither a Distribution nor a PackageInfo: not an installer package");
    }
    for (auto& e : p.xar.entries) {
        if (startsWith(e.path, "Resources/") && e.hasData) p.resources.emplace_back(e.path.substr(10), read(e));
        if (e.type != "directory" || e.path.find('/') != std::string::npos) continue;
        if (auto* info = p.xar.find(e.path + "/PackageInfo")) component(e.path, *info);
    }
    return p;
}

void readArchived(const XarArchive& xar, const XarEntry& entry, const CpioReader::OnEntry& onEntry, const CpioReader::OnData& onData,
                  const CpioReader::OnEnd& onEnd) {
    try {
        CpioReader cpio(onEntry, onData, onEnd);
        Unpacker unpacker(cpio);
        streamXarData(xar, entry, [&](const char* p, size_t n) { unpacker.write(p, n); });
        unpacker.finish();
    } catch (const std::runtime_error& e) {
        throw std::runtime_error(entry.path + ": " + e.what());
    }
}

std::vector<ArchivedFile> readArchivedFiles(const XarArchive& xar, const XarEntry& entry) {
    std::vector<ArchivedFile> out;
    uint64_t left = kMaxScripts;
    auto take = [&](uint64_t n) {
        if (n > left) throw std::runtime_error("larger than 64 MB");
        left -= n;
    };
    readArchived(
        xar, entry,
        [&](const CpioEntry& e) {
            take(kItemCost + e.path.size());
            out.push_back({e, {}});
        },
        [&](const char* p, size_t n) {
            take(n);
            out.back().data.append(p, n);
        },
        [] {});
    return out;
}

} // namespace kompou::pkg
