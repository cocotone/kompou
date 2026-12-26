#include "pkg/XarReader.h"

#include "core/Bytes.h"
#include "core/Compress.h"
#include "core/Inflate.h"
#include "core/Sha1.h"
#include "core/Text.h"
#include "core/Xml.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

constexpr uint64_t kMaxToc = uint64_t(64) << 20;    // the table of contents, extracted (as core/Xml takes it)
constexpr int kMaxDepth = 64;                       // folders in folders
constexpr size_t kMaxName = 1024;
constexpr uint64_t kMaxPaths = uint64_t(64) << 20;  // all paths together: a long name of a folder is in each path below it

uint64_t number(const xml::Node& parent, const char* name) {
    auto* node = parent.child(name);
    if (!node) return 0;
    const std::string text = xml::trimmed(node->text);
    uint64_t v = 0;
    if (text.empty() || text.size() > 18) throw std::runtime_error(std::string("xar: a bad ") + name);
    for (char c : text) {
        if (c < '0' || c > '9') throw std::runtime_error(std::string("xar: a bad ") + name);
        v = v * 10 + uint64_t(c - '0');
    }
    return v;
}

/// Passes `length` bytes of the heap at `offset` on in pieces.
void readHeap(const XarArchive& a, uint64_t offset, uint64_t length, const std::function<void(const char*, size_t)>& sink) {
    if (offset > a.heapSize || length > a.heapSize - offset) throw std::runtime_error("xar: the archive ends early (truncated download?)");
    std::ifstream in(fs::u8path(a.path), std::ios::binary);
    in.seekg(std::streamoff(a.heapStart + offset));
    std::string buffer(size_t(std::min<uint64_t>(length, 1 << 20)), '\0');
    while (length > 0) {
        const size_t n = size_t(std::min<uint64_t>(length, buffer.size()));
        in.read(buffer.data(), std::streamsize(n));
        if (size_t(in.gcount()) != n) throw std::runtime_error("cannot read " + a.path);
        sink(buffer.data(), n);
        length -= n;
    }
}

class TocReader {
public:
    explicit TocReader(XarArchive& a) : a_(a) {}

    void files(const xml::Node& parent, const std::string& folder, int depth) {
        if (depth > kMaxDepth) throw std::runtime_error("xar: folders nested too deep");
        for (auto& node : parent.children) {
            if (node.name != "file") continue;
            XarEntry e = entry(node, folder);
            const std::string path = e.path;
            paths_ += path.size();
            if (paths_ > kMaxPaths) throw std::runtime_error("xar: the paths are too long together");
            if (!a_.index.emplace(path, a_.entries.size()).second) throw std::runtime_error("xar: " + path + " is there twice");
            a_.entries.push_back(std::move(e));
            files(node, path, depth + 1);
        }
    }

private:
    static XarEntry entry(const xml::Node& node, const std::string& folder) {
        auto text = [](const xml::Node& parent, const char* name) {
            auto* n = parent.child(name);
            return n ? xml::trimmed(n->text) : std::string();
        };
        XarEntry e;
        auto* nameNode = node.child("name");
        // Names that are not plain text are in Base64.
        std::string name = !nameNode ? std::string()
                           : nameNode->attributeOr("enctype") == "base64" ? base64Decode(nameNode->text)
                                                                          : xml::trimmed(nameNode->text);
        if (name.empty() || name.size() > kMaxName || name == "." || name == ".." || name.find('/') != std::string::npos ||
            name.find('\0') != std::string::npos)
            throw std::runtime_error("xar: a bad file name '" + name.substr(0, 100) + "'");
        e.path = folder.empty() ? name : folder + "/" + name;
        e.type = text(node, "type");
        for (char c : text(node, "mode")) {
            if (c < '0' || c > '7') throw std::runtime_error("xar: a bad mode of " + e.path);
            e.mode = (e.mode * 8 + uint32_t(c - '0')) & 07777;
        }
        if (auto* data = node.child("data")) {
            e.hasData = true;
            e.offset = number(*data, "offset");
            e.length = number(*data, "length");
            e.size = number(*data, "size");
            if (auto* encoding = data->child("encoding")) e.encoding = encoding->attributeOr("style");
            if (auto* sum = data->child("archived-checksum")) e.checksumStyle = toLowerAscii(sum->attributeOr("style"));
            e.archivedChecksum = toLowerAscii(text(*data, "archived-checksum"));
            e.extractedChecksum = toLowerAscii(text(*data, "extracted-checksum"));
        }
        return e;
    }

    XarArchive& a_;
    uint64_t paths_ = 0;
};

} // namespace

const XarEntry* XarArchive::find(const std::string& p) const {
    auto it = index.find(p);
    return it == index.end() ? nullptr : &entries[it->second];
}

XarArchive readXar(const std::string& path) {
    XarArchive a;
    a.path = path;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    in.seekg(0, std::ios::end);
    const uint64_t fileSize = uint64_t(in.tellg());
    in.seekg(0);
    std::string head(28, '\0');
    in.read(head.data(), 28);
    if (in.gcount() != 28 || head.compare(0, 4, "xar!") != 0) throw std::runtime_error("not a xar archive (a flat .pkg)");
    const uint64_t headerSize = bigEndianAt(head, 4, 2), stored = bigEndianAt(head, 8, 8), extracted = bigEndianAt(head, 16, 8);
    const uint64_t checksumKind = bigEndianAt(head, 24, 4);
    if (headerSize < 28 || stored == 0 || stored > kMaxToc || extracted > kMaxToc) throw std::runtime_error("xar: a bad header");
    if (headerSize + stored > fileSize) throw std::runtime_error("xar: the archive ends early (truncated download?)");
    a.heapStart = headerSize + stored;
    a.heapSize = fileSize - a.heapStart;
    std::string compressed(size_t(stored), '\0');
    in.seekg(std::streamoff(headerSize));
    in.read(compressed.data(), std::streamsize(stored));
    if (uint64_t(in.gcount()) != stored) throw std::runtime_error("cannot read " + path);

    std::string toc;
    Inflater inflater(Inflater::Format::Zlib, [&](const char* p, size_t n) {
        if (n > extracted - toc.size()) throw std::runtime_error("xar: the table of contents is larger than the header says");
        toc.append(p, n);
    });
    inflater.write(compressed.data(), compressed.size());
    inflater.finish();
    if (toc.size() != extracted) throw std::runtime_error("xar: the table of contents is damaged");

    const xml::Node root = xml::parse(toc);
    auto* table = root.name == "xar" ? root.child("toc") : nullptr;
    if (!table) throw std::runtime_error("xar: no table of contents");
    if (checksumKind == 1) {
        // The checksum of the table, as it is stored, is in the heap.
        auto* sum = table->child("checksum");
        std::string digest;
        if (sum && number(*sum, "size") == 20)
            readHeap(a, number(*sum, "offset"), 20, [&](const char* p, size_t n) { digest.append(p, n); });
        if (digest != sha1Digest(compressed)) throw std::runtime_error("xar: the checksum of the table of contents does not match");
    }
    if (auto* time = table->child("creation-time")) a.creationTime = xml::trimmed(time->text);
    for (auto* name : {"signature", "x-signature"}) {
        auto* signature = table->child(name);
        if (!signature) continue;
        a.signature = true;
        auto* key = signature->child("KeyInfo");
        auto* x509 = key ? key->child("X509Data") : nullptr;
        if (x509 && a.certificates.empty())
            for (auto* certificate : x509->all("X509Certificate")) a.certificates.push_back(base64Decode(certificate->text));
    }
    TocReader(a).files(*table, "", 0);
    return a;
}

void streamXarData(const XarArchive& a, const XarEntry& e, const std::function<void(const char*, size_t)>& sink) {
    if (!e.hasData) return;
    const bool zlib = e.encoding == "application/x-gzip";
    if (!zlib && !e.encoding.empty() && e.encoding != "application/octet-stream")
        throw std::runtime_error("xar: " + e.path + " is compressed as " + e.encoding + ", which Kompou does not read");
    const bool check = e.checksumStyle == "sha1";
    Sha1 archived, extracted;
    uint64_t size = 0;
    auto out = [&](const char* p, size_t n) {
        if (n > e.size - size) throw std::runtime_error("xar: " + e.path + " is larger than the table of contents says");
        size += n;
        if (check) extracted.update(p, n);
        sink(p, n);
    };
    Inflater inflater(Inflater::Format::Zlib, out);
    readHeap(a, e.offset, e.length, [&](const char* p, size_t n) {
        if (check) archived.update(p, n);
        if (zlib) inflater.write(p, n);
        else out(p, n);
    });
    if (zlib && e.length) {
        inflater.finish();
        if (inflater.trailing()) throw std::runtime_error("xar: " + e.path + " has data after its end");
    }
    if (size != e.size) throw std::runtime_error("xar: " + e.path + " is smaller than the table of contents says");
    if (check && ((!e.archivedChecksum.empty() && archived.hex() != e.archivedChecksum) ||
                  (!e.extractedChecksum.empty() && extracted.hex() != e.extractedChecksum)))
        throw std::runtime_error("xar: the checksum of " + e.path + " does not match (a damaged package?)");
}

std::string readXarData(const XarArchive& a, const XarEntry& e, uint64_t limit) {
    if (e.size > limit) throw std::runtime_error("xar: " + e.path + " is larger than expected");
    std::string out;
    streamXarData(a, e, [&](const char* p, size_t n) { out.append(p, n); });
    return out;
}

std::optional<int64_t> parseIsoTime(const std::string& t) {
    // YYYY-MM-DDTHH:MM:SS
    if (t.size() < 19 || t[4] != '-' || t[7] != '-' || (t[10] != 'T' && t[10] != ' ') || t[13] != ':' || t[16] != ':')
        return std::nullopt;
    auto num = [&](size_t at, size_t n) -> int64_t {
        int64_t v = 0;
        for (size_t i = at; i < at + n; ++i) {
            if (t[i] < '0' || t[i] > '9') return -1;
            v = v * 10 + (t[i] - '0');
        }
        return v;
    };
    int64_t y = num(0, 4), m = num(5, 2), d = num(8, 2), hh = num(11, 2), mm = num(14, 2), ss = num(17, 2);
    if (y < 0 || m < 1 || m > 12 || d < 1 || d > 31 || hh < 0 || hh > 23 || mm < 0 || mm > 59 || ss < 0 || ss > 60)
        return std::nullopt;
    // Days from a civil date (Howard Hinnant's algorithm), the inverse of isoTime.
    y -= m <= 2;
    int64_t era = (y >= 0 ? y : y - 399) / 400;
    int64_t yoe = y - era * 400;
    int64_t doy = (153 * (m + (m > 2 ? -3 : 9)) + 2) / 5 + d - 1;
    int64_t doe = yoe * 365 + yoe / 4 - yoe / 100 + doy;
    int64_t days = era * 146097 + doe - 719468;
    return days * 86400 + hh * 3600 + mm * 60 + ss;
}

} // namespace kompou::pkg
