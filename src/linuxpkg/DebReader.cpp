#include "linuxpkg/DebReader.h"

#include "core/Text.h"
#include "linuxpkg/Output.h"

#include <filesystem>
#include <functional>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

constexpr size_t kMagic = 8, kMemberHeader = 60;
constexpr size_t kMaxControl = 16u << 20;  // of the control archive, decompressed
constexpr int kMaxMembers = 64;

std::string bytesOf(const std::string& path, uint64_t offset, uint64_t size) {
    std::string out;
    copyFile(path, size, [&](const char* p, size_t n) { out.append(p, n); }, offset);
    return out;
}

uint64_t decimal(const std::string& field) {
    const auto digits = field.substr(0, field.find(' '));
    if (digits.empty() || digits.find_first_not_of("0123456789") != std::string::npos || field.find_first_not_of(' ', digits.size()) != std::string::npos)
        throw std::runtime_error("a damaged header of a member");
    return std::stoull(digits);  // up to 12 digits
}

Compression readMember(const std::string& path, const DebFile::Member& m, const std::function<void(const char*, size_t)>& sink) {
    if (!endsWith(m.name, ".tar")) return unpack(path, m.offset, m.size, m.name, nullptr, sink);
    copyFile(path, m.size, sink, m.offset);
    return Compression::None;
}

} // namespace

DebFile readDeb(const std::string& path) {
    const uint64_t end = fs::file_size(fs::u8path(path));
    if (end < kMagic || bytesOf(path, 0, kMagic) != "!<arch>\n") throw std::runtime_error("it does not start as a .deb");
    DebFile deb;
    int members = 0;
    for (uint64_t at = kMagic; at < end;) {
        std::string h;
        DebFile::Member m;
        try {
            if (end - at < kMemberHeader) throw std::runtime_error("it ends too early");
            h = bytesOf(path, at, kMemberHeader);
            if (h.compare(58, 2, "`\n") != 0 || ++members > kMaxMembers) throw std::runtime_error("a damaged header of a member");
            m.name = h.substr(0, 16);
            m.name.resize(m.name.find_last_not_of(' ') + 1);
            if (!m.name.empty() && m.name.back() == '/') m.name.pop_back();  // as ar of GNU writes it
            m.offset = at + kMemberHeader;
            m.size = decimal(h.substr(48, 10));
            if (m.size > end - m.offset) throw std::runtime_error("it ends too early");
        } catch (const std::runtime_error&) {
            if (deb.data.name.empty()) throw;
            deb.others.push_back("(data after the last one)");  // dpkg reads nothing after the files
            break;
        }
        at = std::min(m.offset + m.size + m.size % 2, end);
        if (!deb.data.name.empty()) {
            deb.others.push_back(m.name);
            continue;
        }
        // In this order (deb(5)); names that start with "_" are for others to ignore.
        if (members == 1) {
            if (m.name != "debian-binary" || m.size > 1024 || !startsWith(bytesOf(path, m.offset, m.size), "2.")) throw std::runtime_error("it is not a .deb of version 2");
            deb.time = int64_t(decimal(h.substr(16, 12)));
        } else if (startsWith(m.name, "control.tar") && deb.control.name.empty()) {
            deb.control = m;
        } else if (startsWith(m.name, "data.tar") && !deb.control.name.empty()) {
            deb.data = m;
        } else if (startsWith(m.name, "_")) {
            deb.others.push_back(m.name);
        } else {
            throw std::runtime_error("it has the unexpected member " + m.name);
        }
    }
    if (deb.data.name.empty()) throw std::runtime_error("it has no control or data archive");

    std::string name;
    TarReader tar(
        [&](const TarEntry& e) {
            name = startsWith(e.path, "./") ? e.path.substr(2) : e.path;
            if (e.kind == TarEntry::Kind::Directory) return;
            if (e.kind != TarEntry::Kind::File || !deb.controls.emplace(name, std::string()).second)
                throw std::runtime_error(deb.control.name + ": an unexpected entry: " + e.path);
        },
        [&](const char* p, size_t n) { deb.controls[name].append(p, n); }, [] {});
    deb.control.compression = readMember(path, deb.control, [&](const char* p, size_t n) {
        if (n > kMaxControl - deb.controlTar.size()) throw std::runtime_error("larger than 16 MB");
        deb.controlTar.append(p, n);
        tar.write(p, n);
    });
    tar.finish();
    return deb;
}

Compression readDebData(const std::string& path, const DebFile& deb, const TarReader::OnEntry& onEntry, const TarReader::OnData& onData,
                        const TarReader::OnEnd& onEnd, const TarReader::OnData& raw) {
    TarReader tar(onEntry, onData, onEnd);
    const auto compression = readMember(path, deb.data, [&](const char* p, size_t n) {
        if (raw) raw(p, n);
        tar.write(p, n);
    });
    tar.finish();
    return compression;
}

} // namespace kompou::linuxpkg
