#include "pkg/Build.h"

#include "core/Compress.h"
#include "pkg/Bom.h"
#include "pkg/Cpio.h"
#include "pkg/Distribution.h"
#include "pkg/Languages.h"
#include "pkg/Uninstaller.h"
#include "pkg/Xar.h"

#include <algorithm>
#include <cstdlib>
#include <ctime>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <random>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

constexpr uint32_t kDir = 0040000, kReg = 0100000;

std::string readAll(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

/// Writes the gzip-compressed cpio Payload of `c` to `path` and returns its Bom entries.
std::vector<BomEntry> writePayload(const ComponentPackage& c, const std::string& path, uint32_t mtime) {
    std::ofstream out(fs::u8path(path), std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + path);
    GzipWriter gz([&](const char* p, size_t n) { out.write(p, std::streamsize(n)); });
    CpioWriter cpio([&](const char* p, size_t n) { gz.write(p, n); });
    std::vector<BomEntry> bom;
    std::string buf(1 << 20, '\0');
    for (auto& item : c.payload) {
        BomEntry e;
        e.path = item.path;
        e.directory = item.directory;
        e.mode = item.mode;
        e.uid = item.uid;
        e.gid = item.gid;
        e.mtime = mtime;
        if (item.directory) {
            cpio.directory(item.path, item.mode, item.uid, item.gid, mtime);
        } else if (!item.link.empty()) {
            cpio.link(item.path, item.mode, item.uid, item.gid, mtime, item.link);
            PosixCksum sum;
            sum.update(item.link);
            e.link = item.link;
            e.size = item.link.size();
            e.cksum = sum.value();
        } else {
            std::ifstream in(fs::u8path(item.source), std::ios::binary);
            if (!in) throw std::runtime_error("cannot read " + item.source);
            cpio.fileHeader(item.path, item.mode, item.uid, item.gid, mtime, item.size);
            PosixCksum sum;
            uint64_t copied = 0;
            while (copied < item.size && in) {
                in.read(buf.data(), std::streamsize(std::min<uint64_t>(buf.size(), item.size - copied)));
                auto n = size_t(in.gcount());
                cpio.data(buf.data(), n);
                sum.update(buf.data(), n);
                copied += n;
            }
            if (copied != item.size) throw std::runtime_error(item.source + " changed while the package was written");
            e.size = item.size;
            e.cksum = sum.value();
        }
        bom.push_back(e);
    }
    cpio.finish();
    gz.finish();
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path);
    return bom;
}

/// The gzip-compressed cpio of the scripts of `c`, a package of `p` ("./preinstall", "./postinstall").
std::string scriptsArchive(const Product& p, const ComponentPackage& c, uint32_t mtime) {
    std::string bytes;
    CpioWriter cpio([&](const char* p, size_t n) { bytes.append(p, n); });
    cpio.directory(".", kDir | 0755, 0, 0, mtime);
    if (!c.postinstall.empty()) cpio.file("./postinstall", kReg | 0755, 0, 0, mtime, readAll(c.postinstall));
    if (!c.postinstallData.empty()) cpio.file("./postinstall", kReg | 0755, 0, 0, mtime, c.postinstallData);
    if (!c.previous.empty()) cpio.file("./postinstall", kReg | 0755, 0, 0, mtime, previousScript(p, c.previous));
    if (!c.preinstall.empty()) cpio.file("./preinstall", kReg | 0755, 0, 0, mtime, readAll(c.preinstall));
    if (!c.preinstallData.empty()) cpio.file("./preinstall", kReg | 0755, 0, 0, mtime, c.preinstallData);
    if (!c.uninstallHook.empty()) cpio.file("./uninstall", kReg | 0755, 0, 0, mtime, readAll(c.uninstallHook));
    cpio.finish();
    return gzipCompress(bytes);
}

/// A file of the archive from bytes in memory, compressed with zlib.
XarFile inMemory(std::string path, std::string data) {
    XarFile f;
    f.path = std::move(path);
    f.data = std::move(data);
    return f;
}

/// Adds a page or picture: a file, or the files of an .rtfd folder, without hidden ones such as .DS_Store.
void addResource(std::vector<XarFile>& files, const Resource& r) {
    const std::string path = "Resources/" + (r.language.empty() ? std::string() : r.language + ".lproj/") + r.name;
    const auto source = fs::u8path(r.source);
    if (!r.data.empty() || !fs::is_directory(source)) {
        files.push_back(inMemory(path, r.data.empty() ? readAll(r.source) : r.data));
        return;
    }
    std::vector<std::string> names;
    for (auto& entry : fs::recursive_directory_iterator(source))
        if (entry.is_regular_file() && entry.path().filename().u8string()[0] != '.')
            names.push_back(entry.path().lexically_relative(source).generic_u8string());
    std::sort(names.begin(), names.end());  // the order of a folder differs between systems
    for (auto& name : names) files.push_back(inMemory(path + "/" + name, readAll((source / fs::u8path(name)).u8string())));
}

fs::path makeWorkFolder() {
    std::random_device rd;
    for (int attempt = 0; attempt < 16; ++attempt) {
        auto dir = fs::temp_directory_path() / ("kompou-pkg-" + std::to_string(rd()));
        std::error_code ec;
        if (fs::create_directory(dir, ec)) return dir;
    }
    throw std::runtime_error("cannot make a work folder in " + fs::temp_directory_path().u8string());
}

} // namespace

std::optional<int64_t> packageTime() {
    const char* env = std::getenv("SOURCE_DATE_EPOCH");
    if (!env || !*env) return int64_t(std::time(nullptr));
    int64_t v = 0;
    for (const char* c = env; *c; ++c) {
        if (*c < '0' || *c > '9' || v > 0xFFFFFFFFll) return std::nullopt;
        v = v * 10 + (*c - '0');
    }
    if (v > 0xFFFFFFFFll) return std::nullopt;
    return v;
}

bool build(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d) {
    fs::path work;
    std::string partial = outPath + ".partial";
    std::error_code ec;
    try {
        work = makeWorkFolder();
        uint32_t mtime = uint32_t(std::clamp<int64_t>(time, 0, 0xFFFFFFFFll));
        std::vector<XarFile> files;
        files.push_back(inMemory("Distribution", distribution(p)));
        for (auto& r : p.resources) addResource(files, r);
        for (auto& l : p.languages) files.push_back(inMemory("Resources/" + l.name + ".lproj/Localizable.strings", stringsFile(l)));
        int n = 0;
        for (auto& c : p.packages) {
            if (!c.payload.empty()) {
                auto payload = (work / ("payload-" + std::to_string(++n))).u8string();
                auto bom = writePayload(c, payload, mtime);
                files.push_back(inMemory(c.fileName + "/Bom", writeBom(bom)));
                XarFile pf;
                pf.path = c.fileName + "/Payload";
                pf.source = payload;
                pf.compress = false;
                files.push_back(pf);
            }
            if (!c.preinstall.empty() || !c.preinstallData.empty() || !c.postinstall.empty() || !c.postinstallData.empty() || !c.previous.empty()) {
                XarFile sf;
                sf.path = c.fileName + "/Scripts";
                sf.data = scriptsArchive(p, c, mtime);
                sf.compress = false;
                files.push_back(sf);
            }
            files.push_back(inMemory(c.fileName + "/PackageInfo", packageInfo(p, c)));
        }
        writeXar(files, partial, time);
        fs::rename(fs::u8path(partial), fs::u8path(outPath));
    } catch (const std::exception& e) {
        d.error("KOMPOU4103", outPath, std::string("the package could not be written: ") + e.what(),
                "Check that the source files can be read and that the output folder exists and is writable.");
        fs::remove(fs::u8path(partial), ec);
        if (!work.empty()) fs::remove_all(work, ec);
        return false;
    }
    fs::remove_all(work, ec);
    return true;
}

} // namespace kompou::pkg
