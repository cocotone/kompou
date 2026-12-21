#include "pkg/Compare.h"

#include "core/Sha1.h"
#include "core/Text.h"
#include "core/Xml.h"
#include "pkg/Read.h"

#include <algorithm>
#include <cstdio>
#include <map>
#include <set>
#include <stdexcept>

namespace kompou::pkg {

namespace {

std::string trimmed(const std::string& s) {
    size_t b = s.find_first_not_of(" \t\r\n"), e = s.find_last_not_of(" \t\r\n");
    return b == std::string::npos ? std::string() : s.substr(b, e - b + 1);
}

void canonical(const xml::Node& n, int depth, std::string& out) {
    std::string pad(size_t(depth) * 2, ' ');
    auto attributes = n.attributes;
    std::sort(attributes.begin(), attributes.end());
    std::string open = "<" + n.name;
    for (auto& [k, v] : attributes) open += " " + k + "=\"" + xml::escape(v) + "\"";
    std::string text = trimmed(n.text);
    if (n.children.empty() && text.empty()) {
        out += pad + open + "/>\n";
        return;
    }
    if (n.children.empty() && text.find('\n') == std::string::npos) {
        out += pad + open + ">" + xml::escape(text) + "</" + n.name + ">\n";
        return;
    }
    out += pad + open + ">\n";
    if (!text.empty())
        for (auto& line : split(text, '\n')) out += pad + "  " + (line.empty() || line.back() != '\r' ? line : line.substr(0, line.size() - 1)) + "\n";
    for (auto& c : n.children) canonical(c, depth + 1, out);
    out += pad + "</" + n.name + ">\n";
}

bool looksLikeText(const std::string& s) {
    return s.size() <= (size_t(1) << 20) && s.find('\0') == std::string::npos;
}

std::string octal(uint32_t mode) {
    char b[16];
    snprintf(b, sizeof b, "%04o", mode & 07777);
    return b;
}

std::string bytes(uint64_t n) { return std::to_string(n) + (n == 1 ? " byte" : " bytes"); }

/// What a package says of one path of its Payload.
struct Item {
    char kind = 'f';  // f file, d folder, l link, o other
    uint32_t mode = 0, uid = 0, gid = 0;
    uint64_t size = 0;
    std::string sha1, link;

    std::string describe() const {
        std::string k = kind == 'd' ? "folder" : kind == 'l' ? "link" : kind == 'f' ? "file" : "other";
        std::string s = k + " " + octal(mode) + " " + std::to_string(uid) + ":" + std::to_string(gid);
        if (kind == 'f') s += ", " + bytes(size);
        if (kind == 'l') s += " -> " + link;
        return s;
    }
};

struct Component {
    std::string packageInfo;
    bool hasPayload = false, hasScripts = false, hasBom = false;
    std::map<std::string, Item> payload;
    std::map<std::string, std::pair<Item, std::string>> scripts;  // with the text
};

struct Snapshot {
    bool productArchive = true;
    std::string distribution;
    std::map<std::string, std::string> resources;
    std::map<std::string, Component> components;  // by folder name
    std::map<std::string, std::string> others;    // the other files of the archive: path -> SHA-1
    bool signature = false;
    std::string signer;  // SHA-1 of the signer's certificate
};

Item itemOf(const CpioEntry& e) {
    Item i;
    i.kind = e.isDirectory() ? 'd' : e.isLink() ? 'l' : e.isFile() ? 'f' : 'o';
    i.mode = e.mode;
    i.uid = e.uid;
    i.gid = e.gid;
    i.size = e.size;
    return i;
}

std::string normalPath(const std::string& p) {
    if (p == "." || p == "./") return ".";
    if (p.rfind("./", 0) == 0) return p;
    return "./" + p;
}

Snapshot snapshot(const std::string& path) {
    Snapshot s;
    PackageArchive a;
    try {
        a = readPackage(path);
    } catch (const std::exception& e) {
        throw std::runtime_error(path + ": " + e.what());
    }
    s.productArchive = a.productArchive;
    s.distribution = canonicalXml(a.distribution);
    for (auto& [name, data] : a.resources) s.resources[name] = data;
    s.signature = a.xar.signature;
    if (!a.xar.certificates.empty()) s.signer = sha1Hex(a.xar.certificates.front());
    std::set<std::string> covered = {"Distribution"};
    for (auto& r : a.resources) covered.insert("Resources/" + r.first);
    try {
        for (auto& c : a.components) {
            Component& out = s.components[c.name];
            std::string prefix = c.name.empty() ? "" : c.name + "/";
            out.packageInfo = canonicalXml(c.packageInfo);
            covered.insert(prefix + "PackageInfo");
            if (c.bom) {
                out.hasBom = true;
                covered.insert(c.bom->path);
            }
            if (c.payload) {
                out.hasPayload = true;
                covered.insert(c.payload->path);
                std::string current;
                Sha1 hash;
                readArchived(
                    a.xar, *c.payload,
                    [&](const CpioEntry& e) {
                        current = normalPath(e.path);
                        out.payload[current] = itemOf(e);
                        hash = Sha1();
                    },
                    [&](const char* p, size_t n) {
                        auto& item = out.payload[current];
                        if (item.kind == 'l') item.link.append(p, n);
                        else hash.update(p, n);
                    },
                    [&] {
                        auto& item = out.payload[current];
                        if (item.kind != 'l') item.sha1 = hash.hex();
                    });
            }
            if (c.scripts) {
                out.hasScripts = true;
                covered.insert(c.scripts->path);
                for (auto& f : readArchivedFiles(a.xar, *c.scripts)) {
                    Item item = itemOf(f.entry);
                    item.sha1 = sha1Hex(f.data);
                    out.scripts[normalPath(f.entry.path)] = {item, f.data};
                }
            }
        }
        for (auto& e : a.xar.entries)
            if (e.hasData && !covered.count(e.path)) s.others[e.path] = sha1Hex(readXarData(a.xar, e));
    } catch (const std::exception& e) {
        throw std::runtime_error(path + ": " + e.what());
    }
    return s;
}

/// Adds `body` under the heading `title`, when there is a body.
void section(std::string& out, const std::string& title, const std::string& body) {
    if (!body.empty()) out += title + "\n" + body;
}

void diffFile(std::string& out, size_t& changes, const std::string& title, const std::string& a, const std::string& b) {
    if (a == b) return;
    if (looksLikeText(a) && looksLikeText(b)) {
        section(out, title, diffLines(a, b, "  ", changes));
        return;
    }
    out += title + "\n  ~ " + bytes(a.size()) + " -> " + bytes(b.size()) + ", other content\n";
    ++changes;
}

void diffComponent(std::string& out, size_t& changes, const std::string& name, const Component& a, const Component& b) {
    std::string prefix = name.empty() ? "" : name + "/";
    section(out, prefix + "PackageInfo", diffLines(a.packageInfo, b.packageInfo, "  ", changes));
    if (a.hasBom != b.hasBom) {
        out += prefix + "Bom\n  " + (b.hasBom ? "+ added" : "- removed") + "\n";
        ++changes;
    }
    if (a.hasPayload != b.hasPayload) {
        out += prefix + "Payload\n  " + (b.hasPayload ? "+ added" : "- removed") + "\n";
        ++changes;
    }
    std::string body;
    for (auto& [path, item] : b.payload) {
        auto it = a.payload.find(path);
        if (it == a.payload.end()) {
            body += "  + " + path + "  " + item.describe() + "\n";
            ++changes;
            continue;
        }
        const Item& old = it->second;
        std::string what;
        auto add = [&](const std::string& s) { what += (what.empty() ? "" : ", ") + s; };
        if (old.kind != item.kind) add("kind: " + old.describe() + " -> " + item.describe());
        else {
            if (old.mode != item.mode) add("mode " + octal(old.mode) + " -> " + octal(item.mode));
            if (old.uid != item.uid || old.gid != item.gid)
                add("owner " + std::to_string(old.uid) + ":" + std::to_string(old.gid) + " -> " + std::to_string(item.uid) + ":" +
                    std::to_string(item.gid));
            if (item.kind == 'l' && old.link != item.link) add("target " + old.link + " -> " + item.link);
            if (item.kind == 'f' && old.size != item.size) add("size " + bytes(old.size) + " -> " + bytes(item.size));
            else if (item.kind == 'f' && old.sha1 != item.sha1) add("content");
        }
        if (!what.empty()) {
            body += "  ~ " + path + "  " + what + "\n";
            ++changes;
        }
    }
    for (auto& [path, item] : a.payload)
        if (!b.payload.count(path)) {
            body += "  - " + path + "  " + item.describe() + "\n";
            ++changes;
        }
    section(out, prefix + "Payload", body);

    if (a.hasScripts != b.hasScripts) {
        out += prefix + "Scripts\n  " + (b.hasScripts ? "+ added" : "- removed") + "\n";
        ++changes;
    }
    std::set<std::string> scripts;
    for (auto& [p, s] : a.scripts) scripts.insert(p);
    for (auto& [p, s] : b.scripts) scripts.insert(p);
    for (auto& p : scripts) {
        auto ia = a.scripts.find(p), ib = b.scripts.find(p);
        std::string title = prefix + "Scripts " + p;
        if (ia == a.scripts.end()) {
            out += title + "\n  + added (" + ib->second.first.describe() + ")\n";
            ++changes;
        } else if (ib == b.scripts.end()) {
            out += title + "\n  - removed\n";
            ++changes;
        } else {
            if (ia->second.first.mode != ib->second.first.mode) {
                out += title + "\n  ~ mode " + octal(ia->second.first.mode) + " -> " + octal(ib->second.first.mode) + "\n";
                ++changes;
            }
            diffFile(out, changes, title, ia->second.second, ib->second.second);
        }
    }
}

} // namespace

std::string canonicalXml(const std::string& text) {
    if (text.empty()) return text;
    try {
        std::string out;
        canonical(xml::parse(text), 0, out);
        return out;
    } catch (const std::exception&) {
        return text;
    }
}

std::string diffLines(const std::string& a, const std::string& b, const std::string& indent, size_t& changes) {
    if (a == b) return {};
    auto la = split(a, '\n'), lb = split(b, '\n');
    // The common lines at both ends first, so that the table below covers only what changed.
    size_t head = 0;
    while (head < la.size() && head < lb.size() && la[head] == lb[head]) ++head;
    size_t tail = 0;
    while (tail < la.size() - head && tail < lb.size() - head && la[la.size() - 1 - tail] == lb[lb.size() - 1 - tail]) ++tail;
    size_t n = la.size() - head - tail, m = lb.size() - head - tail;
    std::string out;
    if (n * m > 4'000'000) {  // too long to match line by line
        out += indent + "~ " + std::to_string(la.size()) + " lines -> " + std::to_string(lb.size()) + " lines\n";
        ++changes;
        return out;
    }
    // The longest common subsequence of the middle lines (dynamic programming, from the end).
    std::vector<uint32_t> lcs((n + 1) * (m + 1), 0);
    auto at = [&](size_t i, size_t j) -> uint32_t& { return lcs[i * (m + 1) + j]; };
    for (size_t i = n; i-- > 0;)
        for (size_t j = m; j-- > 0;)
            at(i, j) = la[head + i] == lb[head + j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
    size_t i = 0, j = 0;
    while (i < n || j < m) {
        if (i < n && j < m && la[head + i] == lb[head + j]) {
            ++i;
            ++j;
        } else if (i < n && (j == m || at(i + 1, j) >= at(i, j + 1))) {
            out += indent + "- " + la[head + i++] + "\n";
            ++changes;
        } else {
            out += indent + "+ " + lb[head + j++] + "\n";
            ++changes;
        }
    }
    return out;
}

PackageDiff diffPackages(const std::string& oldPath, const std::string& newPath) {
    Snapshot a = snapshot(oldPath), b = snapshot(newPath);
    PackageDiff r;
    std::string& out = r.text;
    size_t& changes = r.changes;
    if (a.productArchive != b.productArchive) {
        out += std::string("archive\n  ~ ") + (a.productArchive ? "product archive" : "component package") + " -> " +
               (b.productArchive ? "product archive" : "component package") + "\n";
        ++changes;
    }
    if (a.signature != b.signature || a.signer != b.signer) {
        auto sig = [](const Snapshot& s) {
            return !s.signature ? std::string("not signed")
                                : s.signer.empty() ? std::string("signed") : "signed, certificate SHA-1 " + s.signer;
        };
        out += "signature\n  ~ " + sig(a) + " -> " + sig(b) + "\n";
        ++changes;
    }
    section(out, "Distribution", diffLines(a.distribution, b.distribution, "  ", changes));

    std::set<std::string> resources;
    for (auto& [n, d] : a.resources) resources.insert(n);
    for (auto& [n, d] : b.resources) resources.insert(n);
    for (auto& n : resources) {
        auto ia = a.resources.find(n), ib = b.resources.find(n);
        if (ia == a.resources.end()) {
            out += "Resources/" + n + "\n  + added, " + bytes(ib->second.size()) + "\n";
            ++changes;
        } else if (ib == b.resources.end()) {
            out += "Resources/" + n + "\n  - removed\n";
            ++changes;
        } else {
            diffFile(out, changes, "Resources/" + n, ia->second, ib->second);
        }
    }

    std::vector<std::string> names;  // in the order of the new package, then the removed ones
    for (auto& [n, c] : b.components) names.push_back(n);
    for (auto& [n, c] : a.components)
        if (!b.components.count(n)) names.push_back(n);
    for (auto& n : names) {
        auto ia = a.components.find(n), ib = b.components.find(n);
        std::string label = n.empty() ? "the component package" : n;
        if (ia == a.components.end()) {
            out += label + "\n  + added (" + std::to_string(ib->second.payload.size()) + " entries in the Payload)\n";
            ++changes;
        } else if (ib == b.components.end()) {
            out += label + "\n  - removed\n";
            ++changes;
        } else {
            diffComponent(out, changes, n, ia->second, ib->second);
        }
    }

    std::string others;
    for (auto& [p, h] : b.others) {
        auto it = a.others.find(p);
        if (it == a.others.end()) others += "  + " + p + "\n";
        else if (it->second != h) others += "  ~ " + p + "\n";
        else continue;
        ++changes;
    }
    for (auto& [p, h] : a.others)
        if (!b.others.count(p)) {
            others += "  - " + p + "\n";
            ++changes;
        }
    section(out, "other files", others);
    return r;
}

} // namespace kompou::pkg
