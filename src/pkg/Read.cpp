#include "pkg/Read.h"

#include "core/Compress.h"

#include <memory>
#include <stdexcept>

namespace kompou::pkg {

namespace {

constexpr uint64_t kSmallFile = uint64_t(64) << 20;  // Distribution, PackageInfo, a page of the installer

/// Passes a cpio archive on to `cpio`, after gzip when it is compressed so. The kind is known from the first bytes.
class Unpacker {
public:
    explicit Unpacker(CpioReader& cpio) : cpio_(cpio) {}

    void write(const char* p, size_t n) {
        if (!decided_) {
            head_.append(p, n);
            if (head_.size() < 6) return;
            decide();
            std::string head;
            head.swap(head_);
            pass(head.data(), head.size());
            return;
        }
        pass(p, n);
    }

    void finish() {
        if (!decided_) {
            if (head_.empty()) throw std::runtime_error("an empty archive");
            decide();
            std::string head;
            head.swap(head_);
            pass(head.data(), head.size());
        }
        if (gzip_) gzip_->finish();
        cpio_.finish();
    }

private:
    void decide() {
        decided_ = true;
        auto starts = [&](const char* magic, size_t n) { return head_.size() >= n && head_.compare(0, n, magic, n) == 0; };
        if (starts("\x1f\x8b", 2)) {
            gzip_ = std::make_unique<Inflater>(Inflater::Format::Gzip, [this](const char* p, size_t n) { cpio_.write(p, n); });
        } else if (starts("pbzx", 4)) {
            throw std::runtime_error("the archive is compressed with pbzx (LZMA), as Apple's packages and `pkgbuild --compression latest` write it, which Kompou does not read");
        } else if (starts("BZh", 3)) {
            throw std::runtime_error("the archive is compressed with bzip2, which Kompou does not read");
        } else if (starts("\xfd" "7zXZ", 5)) {
            throw std::runtime_error("the archive is compressed with xz, which Kompou does not read");
        } else if (!starts("0707", 4)) {
            throw std::runtime_error("not a cpio archive");
        }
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
    auto& xar = p.xar;
    auto small = [&](const XarEntry& e) { return readXarData(xar, e, kSmallFile); };
    if (auto* d = xar.find("Distribution")) {
        p.distribution = small(*d);
    } else if (auto* info = xar.find("PackageInfo")) {
        // A component package alone (pkgbuild).
        p.productArchive = false;
        ComponentFolder c;
        c.packageInfo = small(*info);
        c.payload = xar.find("Payload");
        c.scripts = xar.find("Scripts");
        c.bom = xar.find("Bom");
        p.components.push_back(c);
        return p;
    } else {
        throw std::runtime_error("neither a Distribution nor a PackageInfo: not an installer package");
    }
    for (auto& e : xar.entries) {
        if (e.path.rfind("Resources/", 0) == 0 && e.hasData) p.resources.emplace_back(e.path.substr(10), small(e));
        if (e.type != "directory" || e.path.find('/') != std::string::npos) continue;
        auto* info = xar.find(e.path + "/PackageInfo");
        if (!info) continue;
        ComponentFolder c;
        c.name = e.path;
        c.packageInfo = small(*info);
        c.payload = xar.find(e.path + "/Payload");
        c.scripts = xar.find(e.path + "/Scripts");
        c.bom = xar.find(e.path + "/Bom");
        p.components.push_back(c);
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
    uint64_t total = 0;
    readArchived(
        xar, entry, [&](const CpioEntry& e) { out.push_back({e, {}}); },
        [&](const char* p, size_t n) {
            total += n;
            if (total > kSmallFile) throw std::runtime_error("the scripts are larger than expected");
            out.back().data.append(p, n);
        },
        [] {});
    return out;
}

} // namespace kompou::pkg
