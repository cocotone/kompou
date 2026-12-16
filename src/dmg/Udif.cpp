#include "dmg/Udif.h"

#include "core/Compress.h"
#include "core/Sha1.h"

#include <filesystem>
#include <fstream>
#include <vector>

namespace fs = std::filesystem;

namespace kompou::dmg {

namespace {

constexpr uint32_t kSector = 512;
// Zeros with no data. Type 0 (zero fill), and not 2 ("ignore", what hdiutil writes for free space): the
// sectors of type 2 are left out of the partition's checksum (7-Zip reads them so), those of type 0 are
// zeros in it, as they are in the CRC-32 that is written.
constexpr uint32_t kZeroFill = 0x00000000;
constexpr uint32_t kRaw = 0x00000001;
constexpr uint32_t kZlib = 0x80000005;
constexpr uint32_t kTerminator = 0xFFFFFFFF;
constexpr uint32_t kChecksumCrc32 = 2;
constexpr int kLevel = 6;

void put32(std::string& b, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) b[o + i] = char(v >> (24 - 8 * i));
}
void put64(std::string& b, size_t o, uint64_t v) {
    put32(b, o, uint32_t(v >> 32));
    put32(b, o + 4, uint32_t(v));
}

/// UDIFChecksum: the type, the size in bits, then 128 bytes of which the CRC-32 takes the first 4.
void checksum(std::string& b, size_t o, uint32_t crc) {
    put32(b, o, kChecksumCrc32);
    put32(b, o + 4, 32);
    put32(b, o + 8, crc);
}

std::string base64Lines(const std::string& in, const std::string& indent) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string flat;
    for (size_t i = 0; i < in.size(); i += 3) {
        uint32_t v = uint32_t(uint8_t(in[i])) << 16;
        if (i + 1 < in.size()) v |= uint32_t(uint8_t(in[i + 1])) << 8;
        if (i + 2 < in.size()) v |= uint8_t(in[i + 2]);
        flat += abc[(v >> 18) & 63];
        flat += abc[(v >> 12) & 63];
        flat += i + 1 < in.size() ? abc[(v >> 6) & 63] : '=';
        flat += i + 2 < in.size() ? abc[v & 63] : '=';
    }
    std::string out;
    for (size_t i = 0; i < flat.size(); i += 52) out += indent + flat.substr(i, 52) + "\n";
    return out;
}

struct Chunk {
    uint32_t type;
    uint64_t sector, sectors, offset, length;
};

void diskError(Diagnostics& d, const std::string& out, const std::string& what) {
    d.error("KOMPOU4105", out, what, "Check that the output folder exists and can be written, and that the disk has room.");
}

} // namespace

bool writeUdzo(const std::string& rawPath, const std::string& outPath, Diagnostics& d) {
    std::error_code ec;
    uint64_t rawSize = fs::file_size(fs::u8path(rawPath), ec);
    if (ec || rawSize % kSector) {
        diskError(d, outPath, "cannot read the volume image " + rawPath);
        return false;
    }
    std::ifstream in(fs::u8path(rawPath), std::ios::binary);
    std::ofstream out(fs::u8path(outPath), std::ios::binary | std::ios::trunc);
    if (!in || !out) {
        diskError(d, outPath, "cannot write " + outPath);
        return false;
    }
    const uint64_t sectors = rawSize / kSector;
    std::vector<Chunk> chunks;
    std::string buffer(size_t(kUdifChunkSectors) * kSector, '\0');
    uint32_t rawCrc = 0, forkCrc = 0;
    uint64_t offset = 0;
    std::string idSource;
    for (uint64_t sector = 0; sector < sectors; sector += kUdifChunkSectors) {
        uint64_t count = std::min<uint64_t>(kUdifChunkSectors, sectors - sector);
        buffer.resize(size_t(count) * kSector);
        in.read(buffer.data(), std::streamsize(buffer.size()));
        if (size_t(in.gcount()) != buffer.size()) {
            diskError(d, outPath, "cannot read the volume image " + rawPath);
            return false;
        }
        rawCrc = crc32(buffer, rawCrc);
        Chunk c{kZeroFill, sector, count, offset, 0};
        if (buffer.find_first_not_of('\0') != std::string::npos) {
            std::string z = zlibCompress(buffer, kLevel);
            const std::string& data = z.size() < buffer.size() ? z : buffer;
            c.type = &data == &z ? kZlib : kRaw;
            c.length = data.size();
            out.write(data.data(), std::streamsize(data.size()));
            forkCrc = crc32(data, forkCrc);
            idSource += sha1Digest(data);
        }
        // Consecutive zero chunks are one entry.
        if (c.type == kZeroFill && !chunks.empty() && chunks.back().type == kZeroFill) chunks.back().sectors += count;
        else chunks.push_back(c);
        offset += c.length;
    }
    const uint64_t dataLength = offset;

    // The mish table of the one partition.
    std::string mish(204 + 40 * (chunks.size() + 1), '\0');
    mish.replace(0, 4, "mish");
    put32(mish, 4, 1);
    put64(mish, 16, sectors);              // SectorCount (SectorNumber 0, DataOffset 0)
    put32(mish, 32, kUdifChunkSectors + 8);  // BuffersNeeded
    checksum(mish, 64, rawCrc);
    put32(mish, 200, uint32_t(chunks.size() + 1));
    chunks.push_back({kTerminator, sectors, 0, dataLength, 0});
    for (size_t i = 0; i < chunks.size(); ++i) {
        size_t o = 204 + 40 * i;
        put32(mish, o, chunks[i].type);
        put64(mish, o + 8, chunks[i].sector);
        put64(mish, o + 16, chunks[i].sectors);
        put64(mish, o + 24, chunks[i].offset);
        put64(mish, o + 32, chunks[i].length);
    }
    const std::string name = "whole disk (Apple_HFSX : 0)";
    std::string xml =
        "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
        "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
        "<plist version=\"1.0\">\n<dict>\n\t<key>resource-fork</key>\n\t<dict>\n\t\t<key>blkx</key>\n\t\t<array>\n\t\t\t<dict>\n"
        "\t\t\t\t<key>Attributes</key>\n\t\t\t\t<string>0x0050</string>\n"
        "\t\t\t\t<key>CFName</key>\n\t\t\t\t<string>" + name + "</string>\n"
        "\t\t\t\t<key>Data</key>\n\t\t\t\t<data>\n" + base64Lines(mish, "\t\t\t\t") + "\t\t\t\t</data>\n"
        "\t\t\t\t<key>ID</key>\n\t\t\t\t<string>0</string>\n"
        "\t\t\t\t<key>Name</key>\n\t\t\t\t<string>" + name + "</string>\n"
        "\t\t\t</dict>\n\t\t</array>\n\t\t<key>plst</key>\n\t\t<array>\n\t\t\t<dict>\n"
        "\t\t\t\t<key>Attributes</key>\n\t\t\t\t<string>0x0050</string>\n"
        "\t\t\t\t<key>Data</key>\n\t\t\t\t<data>\n" + base64Lines(std::string(0x50, '\0'), "\t\t\t\t") + "\t\t\t\t</data>\n"
        "\t\t\t\t<key>ID</key>\n\t\t\t\t<string>0</string>\n"
        "\t\t\t\t<key>Name</key>\n\t\t\t\t<string></string>\n"
        "\t\t\t</dict>\n\t\t</array>\n\t</dict>\n</dict>\n</plist>\n";
    out.write(xml.data(), std::streamsize(xml.size()));

    // The master checksum covers the partitions' checksums (one here), as big-endian numbers.
    std::string partitionCrcs(4, '\0');
    put32(partitionCrcs, 0, rawCrc);
    std::string koly(512, '\0');
    koly.replace(0, 4, "koly");
    put32(koly, 4, 4);       // version
    put32(koly, 8, 512);     // header size
    put32(koly, 12, 1);      // flags: flattened
    put64(koly, 32, dataLength);
    put32(koly, 56, 1);      // segment 1 of 1
    put32(koly, 60, 1);
    koly.replace(64, 16, sha1Digest(std::string("kompou udif segment") + idSource).substr(0, 16));
    checksum(koly, 80, forkCrc);
    put64(koly, 216, dataLength);  // the XML follows the data fork
    put64(koly, 224, xml.size());
    checksum(koly, 352, crc32(partitionCrcs));
    // Image variant 2, what hdiutil writes for -layout NONE. With 1, hdiutil does not take the file for a
    // disk image ("Not a directory"), though 7-Zip reads it.
    put32(koly, 488, 2);
    put64(koly, 492, sectors);
    out.write(koly.data(), std::streamsize(koly.size()));
    out.close();
    if (!out) {
        diskError(d, outPath, "cannot write " + outPath + " (is the disk full?)");
        return false;
    }
    return true;
}

} // namespace kompou::dmg
