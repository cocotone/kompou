#include "linuxpkg/Deb.h"

#include "core/Compress.h"
#include "core/Paths.h"
#include "core/Text.h"
#include "linuxpkg/Output.h"
#include "linuxpkg/Scripts.h"
#include "linuxpkg/Tar.h"

#include <filesystem>
#include <fstream>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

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

std::string debControlTar(const Product& p, int64_t time) {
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
    return tar;
}

std::string debStart(const std::string& controlTar, uint64_t dataSize, int64_t time) {
    std::string out = "!<arch>\n";
    for (auto& [name, bytes] : {std::pair<std::string, std::string>{"debian-binary", "2.0\n"}, {"control.tar.gz", gzipCompress(controlTar)}})
        out += memberHeader(name, bytes.size(), time) + bytes + (bytes.size() % 2 ? "\n" : "");
    return out + memberHeader("data.tar.gz", dataSize, time);
}

const char* debArchitecture(ir::Platform platform) {
    return platform == ir::Platform::X86 ? "i386" : platform == ir::Platform::Arm64 ? "arm64" : "amd64";
}

std::string debControl(const Product& p) {
    // In KiB, each entry rounded up, as dpkg-gencontrol counts them.
    uint64_t kib = 0;
    for (auto& item : p.items) kib += item.directory || !item.link.empty() ? 1 : (item.size + 1023) / 1024;
    std::string s = "Package: " + p.name + "\nVersion: " + fullVersion(p) + "\nArchitecture: " + debArchitecture(p.platform) + "\nMaintainer: " + p.maintainer +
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
    return writePackage(outPath, d, [&](std::ostream& out) {
        PrivateFolder work("deb");
        const auto data = (work.path / "data.tar.gz").u8string();
        writeData(p, data, time);
        const uint64_t dataSize = fs::file_size(fs::u8path(data));
        out << debStart(debControlTar(p, time), dataSize, time);
        copyFile(data, dataSize, [&](const char* b, size_t n) { out.write(b, std::streamsize(n)); });
        if (dataSize % 2) out << '\n';
    });
}

} // namespace kompou::linuxpkg
