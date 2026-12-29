// What kind of package a file is, from its content: the name says nothing about a file that someone else made.
#pragma once

#include <cstring>
#include <filesystem>
#include <fstream>
#include <string>

namespace kompou {

enum class FileKind { Unknown, Msi, Pkg, Dmg, Deb, Rpm };

/// The kind by the first bytes (a compound file, a xar archive, an ar archive of a .deb, the lead of an .rpm) or by the last 512 (the trailer of a disk image). Unknown when
/// the file cannot be read.
inline FileKind fileKind(const std::string& path) {
    std::ifstream f(std::filesystem::u8path(path), std::ios::binary);
    char head[21] = {};
    f.read(head, 21);
    if (f.gcount() >= 4 && std::memcmp(head, "xar!", 4) == 0) return FileKind::Pkg;
    if (f.gcount() >= 8 && std::memcmp(head, "\xD0\xCF\x11\xE0\xA1\xB1\x1A\xE1", 8) == 0) return FileKind::Msi;
    if (f.gcount() >= 4 && std::memcmp(head, "\xED\xAB\xEE\xDB", 4) == 0) return FileKind::Rpm;
    if (f.gcount() == 21 && std::memcmp(head, "!<arch>\ndebian-binary", 21) == 0) return FileKind::Deb;
    f.clear();
    f.seekg(-512, std::ios::end);
    char trailer[4] = {};
    f.read(trailer, 4);
    return f.gcount() == 4 && std::memcmp(trailer, "koly", 4) == 0 ? FileKind::Dmg : FileKind::Unknown;
}

} // namespace kompou
