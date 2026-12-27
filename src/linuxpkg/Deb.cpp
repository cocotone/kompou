#include "linuxpkg/Deb.h"

#include "core/Compress.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "linuxpkg/Scripts.h"
#include "linuxpkg/Tar.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

/// Copies `size` bytes of the file `path` to `sink`.
void copyFile(const std::string& path, uint64_t size, const std::function<void(const char*, size_t)>& sink) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    std::string buf(1 << 20, '\0');
    while (size > 0) {
        in.read(buf.data(), std::streamsize(std::min<uint64_t>(buf.size(), size)));
        auto n = size_t(std::max<std::streamsize>(in.gcount(), 0));
        if (!n) throw std::runtime_error(path + " changed while the package was written");
        sink(buf.data(), n);
        size -= n;
    }
}

std::string controlArchive(const Product& p, int64_t time) {
    std::string tar;
    TarWriter w([&](const char* b, size_t n) { tar.append(b, n); }, time);
    std::string conffiles;
    for (auto& item : p.items)
        if (item.config) conffiles += item.path + "\n";
    w.directory("./", 0755);
    if (!conffiles.empty()) w.file("./conffiles", 0644, conffiles);
    w.file("./control", 0644, debControl(p));
    for (auto& [name, text] : debScripts(p)) w.file("./" + name, 0755, text);
    w.finish();
    return gzipCompress(tar);
}

void writeData(const Product& p, const std::string& path, int64_t time) {
    std::ofstream out(fs::u8path(path), std::ios::binary | std::ios::trunc);
    GzipWriter gz([&](const char* b, size_t n) { out.write(b, std::streamsize(n)); });
    TarWriter w([&](const char* b, size_t n) { gz.write(b, n); }, time);
    w.directory("./", 0755);
    for (auto& item : p.items) {
        const auto name = "." + item.path;
        if (item.directory) w.directory(name + "/", item.mode);
        else if (!item.link.empty()) w.link(name, item.link);
        else {
            w.fileHeader(name, item.mode, item.size);
            copyFile(item.source, item.size, [&](const char* b, size_t n) { w.data(b, n); });
            w.endFile();
        }
    }
    w.finish();
    gz.finish();
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path);
}

/// The header of a member of an ar archive.
std::string memberHeader(const std::string& name, uint64_t size, int64_t time) {
    auto field = [](std::string s, size_t width) {
        if (s.size() > width) throw std::runtime_error("the package is too large for its format");
        return s + std::string(width - s.size(), ' ');
    };
    return field(name, 16) + field(std::to_string(time), 12) + field("0", 6) + field("0", 6) + field("100644", 8) + field(std::to_string(size), 10) + "`\n";
}

} // namespace

const char* debArchitecture(ir::Platform platform) {
    return platform == ir::Platform::X86 ? "i386" : platform == ir::Platform::Arm64 ? "arm64" : "amd64";
}

std::string debControl(const Product& p) {
    // In KiB, each entry rounded up, as dpkg-gencontrol counts them.
    uint64_t kib = 0;
    for (auto& item : p.items) kib += item.directory || !item.link.empty() ? 1 : (item.size + 1023) / 1024;
    std::string s = "Package: " + p.name + "\nVersion: " + p.version + "\nArchitecture: " + debArchitecture(p.platform) + "\nMaintainer: " + p.maintainer +
                    "\nInstalled-Size: " + std::to_string(kib) + "\n";
    auto field = [&](const char* name, const std::string& value) {
        if (!value.empty()) s += std::string(name) + ": " + value + "\n";
    };
    field("Depends", join(p.deb.depends, ", "));
    field("Recommends", join(p.deb.recommends, ", "));
    field("Conflicts", join(p.deb.conflicts, ", "));
    field("Replaces", join(p.deb.replaces, ", "));
    field("Section", p.deb.section);
    s += "Priority: optional\n";
    field("Homepage", p.homepage);
    field("Description", p.summary);
    if (!p.description.empty())
        for (auto& line : split(p.description, '\n')) s += line.find_first_not_of(" \t") == std::string::npos ? " .\n" : " " + line + "\n";
    return s;
}

bool buildDeb(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d) {
    const auto partial = outPath + ".partial";
    std::error_code ec;
    try {
        PrivateFolder work("deb");
        const auto data = (work.path / "data.tar.gz").u8string();
        writeData(p, data, time);
        std::ofstream out(fs::u8path(partial), std::ios::binary | std::ios::trunc);
        if (!out) throw std::runtime_error("cannot write " + partial);
        auto member = [&](const char* name, uint64_t size, const std::function<void()>& write) {
            out << memberHeader(name, size, time);
            write();
            if (size % 2) out << '\n';
        };
        const std::string version = "2.0\n", control = controlArchive(p, time);
        const uint64_t dataSize = fs::file_size(fs::u8path(data));
        out << "!<arch>\n";
        member("debian-binary", version.size(), [&] { out << version; });
        member("control.tar.gz", control.size(), [&] { out << control; });
        member("data.tar.gz", dataSize, [&] { copyFile(data, dataSize, [&](const char* b, size_t n) { out.write(b, std::streamsize(n)); }); });
        out.close();
        if (!out) throw std::runtime_error("cannot write " + partial);
        fs::rename(fs::u8path(partial), fs::u8path(outPath));
    } catch (const std::exception& e) {
        d.error("KOMPOU4203", outPath, std::string("the package could not be written: ") + e.what(),
                "Check that the source files can be read and that the output folder exists and is writable.");
        fs::remove(fs::u8path(partial), ec);
        return false;
    }
    return true;
}

} // namespace kompou::linuxpkg
