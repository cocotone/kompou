#include "pkg/Xar.h"

#include "core/Compress.h"
#include "core/Sha1.h"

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

} // namespace kompou::pkg
