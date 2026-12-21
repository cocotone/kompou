#include "pkg/Xar.h"

#include "core/Compress.h"
#include "core/Sha1.h"
#include "core/Xml.h"

#include <algorithm>
#include <cctype>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <fstream>
#include <memory>
#include <stdexcept>

namespace fs = std::filesystem;

namespace kompou::pkg {

namespace {

constexpr size_t kChecksumSize = 20;  // SHA-1

std::string xmlEscape(const std::string& s) {
    std::string out;
    for (char c : s) {
        switch (c) {
        case '&': out += "&amp;"; break;
        case '<': out += "&lt;"; break;
        case '>': out += "&gt;"; break;
        case '"': out += "&quot;"; break;
        default: out += c;
        }
    }
    return out;
}

std::string octalMode(uint32_t mode) {
    std::string s;
    for (int shift = 9; shift >= 0; shift -= 3) s += char('0' + ((mode >> shift) & 7));
    return s;
}

/// A node of the TOC: a directory with children, or a file with data.
struct Node {
    std::string name;
    bool directory = false;
    const XarFile* file = nullptr;
    std::vector<std::unique_ptr<Node>> children;
    uint64_t id = 0;
    // data
    std::string stored;        // the stored bytes of `data` files
    uint64_t length = 0, size = 0, offset = 0;
    std::string archivedSha1, extractedSha1;
};

void beN(std::string& out, uint64_t v, int bytes) {
    for (int i = bytes - 1; i >= 0; --i) out += char(uint8_t(v >> (8 * i)));
}

void readFile(const std::string& path, const std::function<void(const char*, size_t)>& f) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    std::string buf(1 << 20, '\0');
    while (in) {
        in.read(buf.data(), std::streamsize(buf.size()));
        if (in.gcount() > 0) f(buf.data(), size_t(in.gcount()));
    }
    if (in.bad()) throw std::runtime_error("cannot read " + path);
}

class TocWriter {
public:
    explicit TocWriter(std::string time) : time_(std::move(time)) {}
    std::string xml(const std::vector<std::unique_ptr<Node>>& top) {
        out_ = "<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<xar>\n <toc>\n";
        out_ += "  <creation-time>" + time_ + "</creation-time>\n";
        out_ += "  <checksum style=\"sha1\">\n   <offset>0</offset>\n   <size>" + std::to_string(kChecksumSize) +
                "</size>\n  </checksum>\n";
        for (auto& n : top) node(*n, 2);
        out_ += " </toc>\n</xar>\n";
        return out_;
    }

private:
    void line(int depth, const std::string& text) { out_ += std::string(size_t(depth), ' ') + text + "\n"; }
    void node(const Node& n, int depth) {
        line(depth, "<file id=\"" + std::to_string(n.id) + "\">");
        int d = depth + 1;
        if (!n.directory) {
            line(d, "<data>");
            line(d + 1, "<length>" + std::to_string(n.length) + "</length>");
            line(d + 1, "<offset>" + std::to_string(n.offset) + "</offset>");
            line(d + 1, "<size>" + std::to_string(n.size) + "</size>");
            bool zlib = n.file->source.empty() && n.file->compress;
            line(d + 1, std::string("<encoding style=\"") + (zlib ? "application/x-gzip" : "application/octet-stream") + "\"/>");
            line(d + 1, "<extracted-checksum style=\"sha1\">" + n.extractedSha1 + "</extracted-checksum>");
            line(d + 1, "<archived-checksum style=\"sha1\">" + n.archivedSha1 + "</archived-checksum>");
            line(d, "</data>");
        }
        std::string t = time_ + "Z";
        line(d, "<ctime>" + t + "</ctime>");
        line(d, "<mtime>" + t + "</mtime>");
        line(d, "<atime>" + t + "</atime>");
        line(d, "<group>wheel</group>");
        line(d, "<gid>0</gid>");
        line(d, "<user>root</user>");
        line(d, "<uid>0</uid>");
        line(d, "<mode>" + octalMode(n.directory ? 0755 : n.file->mode) + "</mode>");
        line(d, std::string("<type>") + (n.directory ? "directory" : "file") + "</type>");
        line(d, "<name>" + xmlEscape(n.name) + "</name>");
        for (auto& c : n.children) node(*c, d);
        line(depth, "</file>");
    }
    std::string time_;
    std::string out_;
};

} // namespace

std::string isoTime(int64_t seconds) {
    // Days to a civil date (Howard Hinnant's algorithm), so that no time zone or C library is involved.
    int64_t days = seconds >= 0 ? seconds / 86400 : (seconds - 86399) / 86400;
    int64_t rest = seconds - days * 86400;
    int64_t z = days + 719468;
    int64_t era = (z >= 0 ? z : z - 146096) / 146097;
    int64_t doe = z - era * 146097;
    int64_t yoe = (doe - doe / 1460 + doe / 36524 - doe / 146096) / 365;
    int64_t y = yoe + era * 400;
    int64_t doy = doe - (365 * yoe + yoe / 4 - yoe / 100);
    int64_t mp = (5 * doy + 2) / 153;
    int64_t d = doy - (153 * mp + 2) / 5 + 1;
    int64_t m = mp < 10 ? mp + 3 : mp - 9;
    if (m <= 2) ++y;
    // Room for six of the longest long long (20 characters each), so that nothing can be cut off and GCC sees that
    // too (-Wformat-truncation); a real date needs 20.
    char buf[128];
    snprintf(buf, sizeof buf, "%04lld-%02lld-%02lldT%02lld:%02lld:%02lld", (long long)y, (long long)m, (long long)d,
             (long long)(rest / 3600), (long long)(rest / 60 % 60), (long long)(rest % 60));
    return buf;
}

void writeXar(const std::vector<XarFile>& files, const std::string& outPath, int64_t time) {
    // The tree, in the order of `files`.
    std::vector<std::unique_ptr<Node>> top;
    std::vector<Node*> order;  // id order
    for (auto& f : files) {
        auto* level = &top;
        size_t start = 0;
        for (;;) {
            auto slash = f.path.find('/', start);
            std::string part = f.path.substr(start, slash == std::string::npos ? std::string::npos : slash - start);
            if (part.empty()) throw std::invalid_argument("xar: bad path " + f.path);
            bool last = slash == std::string::npos;
            Node* found = nullptr;
            for (auto& n : *level)
                if (n->name == part) found = n.get();
            if (found && (last || !found->directory)) throw std::invalid_argument("xar: " + f.path + " twice");
            if (!found) {
                level->push_back(std::make_unique<Node>());
                found = level->back().get();
                found->name = part;
                found->directory = !last;
                found->file = last ? &f : nullptr;
                found->id = order.size() + 1;
                order.push_back(found);
            }
            if (last) break;
            level = &found->children;
            start = slash + 1;
        }
    }

    // The data: stored bytes, sizes and checksums, and the heap offsets in id order.
    uint64_t offset = kChecksumSize;
    for (auto* n : order) {
        if (n->directory) continue;
        auto& f = *n->file;
        if (f.source.empty()) {
            n->stored = f.compress ? zlibCompress(f.data) : f.data;
            n->size = f.data.size();
            n->extractedSha1 = sha1Hex(f.data);
            n->archivedSha1 = sha1Hex(n->stored);
            n->length = n->stored.size();
        } else {
            Sha1 h;
            uint64_t size = 0;
            readFile(f.source, [&](const char* p, size_t len) {
                h.update(p, len);
                size += len;
            });
            n->size = n->length = size;
            n->extractedSha1 = n->archivedSha1 = h.hex();
        }
        n->offset = offset;
        offset += n->length;
    }

    std::string toc = TocWriter(isoTime(time)).xml(top);
    std::string tocCompressed = zlibCompress(toc);
    std::string header = "xar!";
    beN(header, 28, 2);
    beN(header, 1, 2);
    beN(header, tocCompressed.size(), 8);
    beN(header, toc.size(), 8);
    beN(header, 1, 4);  // SHA-1

    std::ofstream out(fs::u8path(outPath), std::ios::binary | std::ios::trunc);
    if (!out) throw std::runtime_error("cannot write " + outPath);
    out.write(header.data(), std::streamsize(header.size()));
    out.write(tocCompressed.data(), std::streamsize(tocCompressed.size()));
    std::string digest = sha1Digest(tocCompressed);
    out.write(digest.data(), std::streamsize(digest.size()));
    for (auto* n : order) {
        if (n->directory) continue;
        if (n->file->source.empty()) {
            out.write(n->stored.data(), std::streamsize(n->stored.size()));
        } else {
            uint64_t copied = 0;
            readFile(n->file->source, [&](const char* p, size_t len) {
                out.write(p, std::streamsize(len));
                copied += len;
            });
            if (copied != n->length) throw std::runtime_error(n->file->source + " changed while the package was written");
        }
    }
    out.close();
    if (!out) throw std::runtime_error("cannot write " + outPath);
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

namespace {

uint64_t getBe(const char* p, int bytes) {
    uint64_t v = 0;
    for (int i = 0; i < bytes; ++i) v = v << 8 | uint8_t(p[i]);
    return v;
}

std::string base64Decode(const std::string& in) {
    std::string out;
    uint32_t acc = 0;
    int bits = 0;
    for (char c : in) {
        int v = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
                : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (v < 0) continue;  // white space, '='
        acc = acc << 6 | uint32_t(v);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((acc >> bits) & 0xFF);
        }
    }
    return out;
}

uint64_t toNumber(const std::string& text, const char* what) {
    uint64_t v = 0;
    size_t i = 0;
    while (i < text.size() && (text[i] == ' ' || text[i] == '\n' || text[i] == '\t' || text[i] == '\r')) ++i;
    size_t start = i;
    for (; i < text.size() && text[i] >= '0' && text[i] <= '9'; ++i) {
        if (v > (UINT64_MAX - 9) / 10) throw std::runtime_error(std::string("xar: the ") + what + " is too large");
        v = v * 10 + uint64_t(text[i] - '0');
    }
    if (i == start) throw std::runtime_error(std::string("xar: the ") + what + " is not a number");
    return v;
}

std::string trimmed(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

void collect(const xml::Node& file, const std::string& parent, std::vector<XarEntry>& out, int depth) {
    if (depth > 64) throw std::runtime_error("xar: folders nested too deep");
    XarEntry e;
    auto* name = file.child("name");
    if (!name) throw std::runtime_error("xar: a file without a name");
    std::string n = trimmed(name->text);
    if (n.empty() || n == "." || n == ".." || n.find('/') != std::string::npos)
        throw std::runtime_error("xar: a bad file name '" + n + "'");
    e.path = parent.empty() ? n : parent + "/" + n;
    if (auto* type = file.child("type")) {
        e.type = trimmed(type->text);
        if (e.type == "symlink") e.linkTarget = type->attributeOr("link");
    }
    if (auto* link = file.child("link")) e.linkTarget = trimmed(link->text);
    if (auto* mode = file.child("mode")) {
        std::string m = trimmed(mode->text);
        uint32_t v = 0;
        for (char c : m)
            if (c >= '0' && c <= '7') v = v * 8 + uint32_t(c - '0');
        e.mode = v & 07777;
    }
    if (auto* data = file.child("data")) {
        e.hasData = true;
        if (auto* x = data->child("offset")) e.offset = toNumber(x->text, "offset");
        if (auto* x = data->child("length")) e.length = toNumber(x->text, "length");
        if (auto* x = data->child("size")) e.size = toNumber(x->text, "size");
        if (auto* x = data->child("encoding")) e.encoding = x->attributeOr("style");
        if (auto* x = data->child("archived-checksum")) {
            e.archivedChecksum = trimmed(x->text);
            e.checksumStyle = x->attributeOr("style");
        }
        if (auto* x = data->child("extracted-checksum")) e.extractedChecksum = trimmed(x->text);
    }
    for (auto& c : e.checksumStyle) c = char(std::tolower(static_cast<unsigned char>(c)));
    out.push_back(e);
    for (auto* child : file.all("file")) collect(*child, e.path, out, depth + 1);
}

/// Reads `length` bytes of the heap at `offset` and passes them on in pieces.
void readHeap(const XarArchive& a, uint64_t offset, uint64_t length, const std::function<void(const char*, size_t)>& f) {
    std::ifstream in(fs::u8path(a.path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + a.path);
    in.seekg(std::streamoff(a.heapStart + offset));
    std::string buf(size_t(1) << 20, '\0');
    while (length > 0) {
        size_t n = size_t(std::min<uint64_t>(length, buf.size()));
        in.read(buf.data(), std::streamsize(n));
        if (size_t(in.gcount()) != n) throw std::runtime_error("xar: the archive ends early (truncated download?)");
        f(buf.data(), n);
        length -= n;
    }
}

} // namespace

const XarEntry* XarArchive::find(const std::string& p) const {
    for (auto& e : entries)
        if (e.path == p) return &e;
    return nullptr;
}

XarArchive readXar(const std::string& path) {
    XarArchive a;
    a.path = path;
    std::ifstream in(fs::u8path(path), std::ios::binary);
    if (!in) throw std::runtime_error("cannot read " + path);
    char head[28];
    in.read(head, 28);
    if (in.gcount() != 28 || std::string(head, 4) != "xar!") throw std::runtime_error("not a xar archive (a flat .pkg)");
    uint64_t headerSize = getBe(head + 4, 2);
    uint64_t compressed = getBe(head + 8, 8), uncompressed = getBe(head + 16, 8);
    uint32_t checksumKind = uint32_t(getBe(head + 24, 4));
    if (headerSize < 28 || compressed == 0 || compressed > (uint64_t(64) << 20) || uncompressed > (uint64_t(256) << 20))
        throw std::runtime_error("xar: a bad header");
    in.seekg(std::streamoff(headerSize));
    std::string tocCompressed(size_t(compressed), '\0');
    in.read(tocCompressed.data(), std::streamsize(compressed));
    if (uint64_t(in.gcount()) != compressed) throw std::runtime_error("xar: the archive ends early (truncated download?)");
    auto toc = zlibDecompress(tocCompressed);
    if (!toc || toc->size() != uncompressed) throw std::runtime_error("xar: the table of contents is damaged");
    a.toc = std::move(*toc);
    a.heapStart = headerSize + compressed;

    xml::Node root = xml::parse(a.toc);
    auto* tocNode = root.name == "xar" ? root.child("toc") : nullptr;
    if (!tocNode) throw std::runtime_error("xar: no <toc> in the table of contents");
    if (auto* t = tocNode->child("creation-time")) a.creationTime = trimmed(t->text);
    // The checksum of the TOC, at its place in the heap.
    if (auto* sum = tocNode->child("checksum"); sum && checksumKind == 1) {
        uint64_t offset = sum->child("offset") ? toNumber(sum->child("offset")->text, "offset") : 0;
        uint64_t size = sum->child("size") ? toNumber(sum->child("size")->text, "size") : 0;
        if (size == 20) {
            std::string stored;
            readHeap(a, offset, 20, [&](const char* p, size_t n) { stored.append(p, n); });
            if (stored != sha1Digest(tocCompressed)) throw std::runtime_error("xar: the checksum of the table of contents does not match");
        }
    }
    for (auto* sig : {tocNode->child("signature"), tocNode->child("x-signature")}) {
        if (!sig) continue;
        a.signature = true;
        if (auto* info = sig->child("KeyInfo"))
            if (auto* x509 = info->child("X509Data"))
                for (auto* cert : x509->all("X509Certificate")) a.certificates.push_back(base64Decode(cert->text));
    }
    for (auto* file : tocNode->all("file")) collect(*file, "", a.entries, 0);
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
        if (check) extracted.update(p, n);
        size += n;
        sink(p, n);
    };
    Inflater inflater(Inflater::Format::Zlib, out);
    readHeap(a, e.offset, e.length, [&](const char* p, size_t n) {
        if (check) archived.update(p, n);
        if (zlib) inflater.write(p, n);
        else out(p, n);
    });
    if (zlib) inflater.finish();
    if (check && !e.archivedChecksum.empty() && archived.hex() != e.archivedChecksum)
        throw std::runtime_error("xar: the checksum of " + e.path + " does not match (a damaged package?)");
    if (check && zlib && !e.extractedChecksum.empty() && extracted.hex() != e.extractedChecksum)
        throw std::runtime_error("xar: the checksum of the data of " + e.path + " does not match (a damaged package?)");
    if (e.size && size != e.size) throw std::runtime_error("xar: " + e.path + " has another size than the table of contents says");
}

std::string readXarData(const XarArchive& a, const XarEntry& e, uint64_t limit) {
    if (e.size > limit) throw std::runtime_error("xar: " + e.path + " is larger than expected");
    std::string out;
    streamXarData(a, e, [&](const char* p, size_t n) {
        if (out.size() + n > limit) throw std::runtime_error("xar: " + e.path + " is larger than expected");
        out.append(p, n);
    });
    return out;
}

} // namespace kompou::pkg
