#include "pkg/Compare.h"

#include "core/Sha1.h"
#include "core/Text.h"
#include "core/Xml.h"
#include "pkg/OtherTools.h"
#include "pkg/Read.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <filesystem>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
#include <tuple>
#include <unordered_map>
#include <utility>
#include <vector>

namespace kompou::pkg {

namespace {

constexpr size_t kMaxItems = 1000000;             // of all Payloads and Scripts of a package
constexpr uint64_t kMaxPathBytes = 256u << 20;    // of their paths and the targets of the links, together
constexpr uint64_t kItemCost = 1024;              // what an item counts at least, for Budget::data
constexpr uint64_t kMinData = uint64_t(1) << 30;  // the data of a package: this, and kMaxGrowth times its size
constexpr uint64_t kMaxGrowth = 200;
constexpr size_t kMaxText = 1u << 20;             // a longer text, or XML with one element per line, is compared as bytes
constexpr uint64_t kMaxTexts = 64u << 20;         // the scripts of a package that are kept as text
constexpr uint64_t kMaxPairs = 4000000;           // pairs of lines to match, of one text
constexpr uint64_t kMaxAllPairs = 200000000;      // of all texts

/// What reading a package may still take.
struct Budget {
    uint64_t data = 0, paths = kMaxPathBytes, texts = kMaxTexts;
    size_t items = kMaxItems;

    void takeData(uint64_t n) {
        if (n > data) throw std::runtime_error("its files take more than 1 GB and more than 200 times the size of the package");
        data -= n;
    }
    void takeItem(uint64_t pathBytes) {
        if (!items || pathBytes > paths) throw std::runtime_error("the package has too many files");
        --items;
        paths -= pathBytes;
    }
};

/// An item of a Payload or Scripts.
struct Item {
    uint32_t mode = 0, uid = 0, gid = 0;  // mode: with the kind
    uint64_t size = 0;
    std::string content;              // the SHA-1 of the data, or the target of a link
    std::optional<std::string> text;  // of a script
    bool is(uint32_t kind) const { return (mode & 0170000) == kind; }
    bool isLink() const { return is(0120000); }
};

/// By path. One that is there again has the next number, so that an archive cannot hide an item behind another.
using Items = std::map<std::pair<std::string, int>, Item>;

struct Component {
    std::string packageInfo;
    bool bom = false;
    std::optional<Items> payload, scripts;
};

/// What is compared of a package.
struct Snapshot {
    PackageArchive archive;
    std::string signature;
    std::map<std::string, const std::string*> resources;  // in `archive`
    std::map<std::string, Component> components;          // by the name of the folder
    std::map<std::string, std::string> others;            // the other files of the archive: their type and SHA-1
};

Items readItems(const XarArchive& xar, const XarEntry& entry, bool texts, Budget& budget) {
    Items items;
    Item* item = nullptr;
    Sha1 hash;
    budget.takeData(std::max(entry.length, entry.size));
    readArchived(
        xar, entry,
        [&](const CpioEntry& e) {
            budget.takeItem(e.path.size() + (e.isLink() ? e.size : 0));
            budget.takeData(kItemCost);
            budget.takeData(e.size);
            auto last = items.upper_bound({e.path, INT_MAX});
            const int number = last != items.begin() && std::prev(last)->first.first == e.path ? std::prev(last)->first.second + 1 : 1;
            item = &items[{e.path, number}];
            item->mode = e.mode;
            item->uid = e.uid;
            item->gid = e.gid;
            item->size = e.size;
            if (texts && e.isFile() && e.size <= kMaxText && e.size <= budget.texts) {
                budget.texts -= e.size;
                item->text.emplace();
            }
            hash = Sha1();
        },
        [&](const char* p, size_t n) {
            if (item->isLink()) item->content.append(p, n);
            else hash.update(p, n);
            if (item->text) item->text->append(p, n);
        },
        [&] {
            if (!item->isLink()) item->content = hash.digest();
        });
    return items;
}

Snapshot readSnapshot(const std::string& path) {
    Snapshot s;
    s.archive = readPackage(path);
    const auto& xar = s.archive.xar;
    Budget budget;
    const uint64_t size = std::filesystem::file_size(std::filesystem::u8path(path));
    budget.data = size > (UINT64_MAX - kMinData) / kMaxGrowth ? UINT64_MAX : kMinData + size * kMaxGrowth;

    s.signature = !xar.signature ? "not signed"
                  : xar.certificates.empty() ? "signed"
                                             : "signed, the certificate has the SHA-1 " + sha1Hex(xar.certificates.front());
    std::map<std::string, bool> compared{{"Distribution", true}};
    for (auto& [name, data] : s.archive.resources) {
        s.resources[name] = &data;
        compared["Resources/" + name] = true;
    }
    for (auto& c : s.archive.components) {
        Component& to = s.components[c.name];
        to.packageInfo = c.packageInfo;
        to.bom = c.bom != nullptr;
        if (c.payload) to.payload = readItems(xar, *c.payload, false, budget);
        if (c.scripts) to.scripts = readItems(xar, *c.scripts, true, budget);
        compared[(c.name.empty() ? "" : c.name + "/") + "PackageInfo"] = true;
        for (auto* e : {c.payload, c.scripts, c.bom})
            if (e) compared[e->path] = true;
    }
    for (auto& e : xar.entries) {
        if (e.type == "directory" || compared.count(e.path)) continue;
        std::string& content = s.others[e.path];
        content = e.type + ":";
        if (!e.hasData) continue;
        budget.takeData(std::max(e.length, e.size));
        Sha1 hash;
        streamXarData(xar, e, [&](const char* p, size_t n) { hash.update(p, n); });
        content += hash.digest();
    }
    return s;
}

// ------------------------------------------------------------------ texts

std::string escaped(const std::string& s) {
    std::string out;
    for (char c : s) {
        if (c == '&') out += "&amp;";
        else if (c == '<') out += "&lt;";
        else if (c == '"') out += "&quot;";
        else if (c == '\n') out += "&#10;";
        else out += c;
    }
    return out;
}

/// Writes `n` with one element per line; whether it stays below kMaxText. A text of several lines, a script most often, is not
/// escaped, to be readable.
bool writeElement(const xml::Node& n, size_t depth, std::string& out) {
    const std::string pad(depth * 2, ' ');
    auto attributes = n.attributes;
    std::sort(attributes.begin(), attributes.end());
    out += pad + "<" + n.name;
    for (auto& [k, v] : attributes) out += " " + k + "=\"" + escaped(v) + "\"";
    const std::string text = xml::trimmed(n.text);
    if (n.children.empty() && text.empty()) {
        out += "/>\n";
    } else if (n.children.empty() && text.find('\n') == std::string::npos) {
        out += ">" + escaped(text) + "</" + n.name + ">\n";
    } else {
        out += ">\n";
        if (!text.empty())
            for (auto& line : split(text, '\n')) out += pad + "  " + line + "\n";
        for (auto& c : n.children)
            if (!writeElement(c, depth + 1, out)) return false;
        out += pad + "</" + n.name + ">\n";
    }
    return out.size() <= kMaxText;
}

/// The XML with one element per line; nothing when it is not XML or is too long that way.
std::optional<std::string> elements(const std::string& text) {
    std::string out;
    try {
        if (writeElement(xml::parse(text), 0, out)) return out;
    } catch (const std::runtime_error&) {
    }
    return std::nullopt;
}

bool isText(const std::string& s) { return s.size() <= kMaxText && s.find('\0') == std::string::npos && narrow(widen(s)) == s; }

std::string count(uint64_t n, const std::string& what) { return std::to_string(n) + " " + what + (n == 1 ? "" : "s"); }
std::string bytes(uint64_t n) { return count(n, "byte"); }

std::string octal(uint32_t mode) {
    char b[16];
    std::snprintf(b, sizeof b, "%04o", mode & 07777);
    return b;
}

std::string describe(const Item& i) {
    const std::string kind = i.is(0100000) ? "file" : i.is(0040000) ? "folder" : i.isLink() ? "link" : "special file";
    return kind + " " + octal(i.mode) + " " + std::to_string(i.uid) + ":" + std::to_string(i.gid) +
           (i.isLink() ? " -> " + i.content : i.is(0100000) ? ", " + bytes(i.size) : "");
}

// ------------------------------------------------------------------ the comparison

/// Calls f(key, old, new) for the keys of both maps in their order, with null for a value that one does not have.
template <class Map, class F>
void forBoth(const Map& a, const Map& b, F f) {
    const typename Map::mapped_type* none = nullptr;
    auto i = a.begin(), j = b.begin();
    while (i != a.end() || j != b.end()) {
        if (j == b.end() || (i != a.end() && i->first < j->first)) {
            f(i->first, &i->second, none);
            ++i;
        } else if (i == a.end() || j->first < i->first) {
            f(j->first, none, &j->second);
            ++j;
        } else {
            f(i->first, &i->second, &j->second);
            ++i;
            ++j;
        }
    }
}

class Comparer {
public:
    explicit Comparer(PackageDiff& diff) : out_(diff) {}

    void packages(const Snapshot& a, const Snapshot& b) {
        section("archive");
        const auto kind = [](const Snapshot& s) { return s.archive.productArchive ? "product archive" : "component package"; };
        if (a.archive.productArchive != b.archive.productArchive) changed(std::string(kind(a)) + " -> " + kind(b));
        section("signature");
        if (a.signature != b.signature) changed(a.signature + " -> " + b.signature);
        section("Distribution");  // a component package has none
        if (a.archive.productArchive == b.archive.productArchive) xmlTexts(a.archive.distribution, b.archive.distribution);
        forBoth(a.resources, b.resources, [&](const std::string& name, auto* x, auto* y) {
            section("Resources/" + name);
            if (!x) line('+', "added, " + bytes((*y)->size()));
            else if (!y) line('-', "removed, " + bytes((*x)->size()));
            else texts(**x, **y);
        });
        const auto pairs = sameIdentifiers(a.components, b.components);
        std::set<std::string> done;  // of `b`
        for (auto& [name, other] : pairs) done.insert(other);
        forBoth(a.components, b.components, [&](const std::string& name, const Component* x, const Component* y) {
            if (auto pair = x ? pairs.find(name) : pairs.end(); pair != pairs.end()) {
                section(shownFolder(name) + " and " + shownFolder(pair->second));
                changed("the same package in another folder");
                component(name, x, &b.components.at(pair->second));
            } else if (x || !done.count(name)) {
                component(name, x, y);
            }
        });
        section("other files");
        forBoth(a.others, b.others, [&](const std::string& path, auto* x, auto* y) {
            if (!x || !y) line(x ? '-' : '+', path);
            else if (*x != *y) changed(path);
        });
        if (!out_.changes) out_.text = "no differences\n";
    }

private:
    /// The heading of the lines that follow, printed with the first one.
    void section(std::string title) { title_ = std::move(title); }

    void line(char sign, const std::string& s) {
        if (!title_.empty()) out_.text += printable(title_) + "\n";
        title_.clear();
        out_.text += std::string("  ") + sign + " " + printable(s) + "\n";
        ++out_.changes;
    }
    void changed(const std::string& s) { line('~', s); }

    static std::string shownFolder(const std::string& name) { return name.empty() ? "the component package" : name; }

    /// An attribute of the PackageInfo, or nothing when that is no XML.
    static std::string infoOf(const Component& c, const char* attribute) {
        try {
            return xml::parse(c.packageInfo).attributeOr(attribute);
        } catch (const std::runtime_error&) {
            return {};
        }
    }

    /// The component packages that are in one archive only, by their folder, but have the identifier of one that is only in the
    /// other: the folder in `a` -> that in `b`. An identifier that several of them have says nothing.
    static std::map<std::string, std::string> sameIdentifiers(const std::map<std::string, Component>& a, const std::map<std::string, Component>& b) {
        std::map<std::string, std::vector<std::string>> of[2];
        forBoth(a, b, [&](const std::string& name, const Component* x, const Component* y) {
            if (x && y) return;
            if (const auto id = infoOf(x ? *x : *y, "identifier"); !id.empty()) of[x ? 0 : 1][id].push_back(name);
        });
        std::map<std::string, std::string> out;
        for (auto& [id, names] : of[0])
            if (auto it = of[1].find(id); it != of[1].end() && names.size() == 1 && it->second.size() == 1) out[names[0]] = it->second[0];
        return out;
    }

    /// The items with the paths that they have on the Mac, below the install-location `root`.
    static Items installedItems(const Items& items, const std::string& root) {
        Items out;
        for (auto& [key, item] : items) {
            std::string path = key.first;
            if (root != "/" && path == ".") path += root;
            else if (root != "/" && startsWith(path, "./")) path = "." + root + path.substr(1);
            out.emplace(std::pair(std::move(path), key.second), item);
        }
        return out;
    }

    void component(const std::string& name, const Component* a, const Component* b) {
        const std::string prefix = name.empty() ? "" : name + "/";
        if (!a || !b) {
            section(shownFolder(name));
            const Component& c = a ? *a : *b;
            line(a ? '-' : '+', std::string(a ? "removed" : "added") + ", " + count(c.payload ? c.payload->size() : 0, "item") + " in its Payload");
            return;
        }
        section(prefix + "PackageInfo");
        xmlTexts(a->packageInfo, b->packageInfo);
        // The same files can be there with another install-location: "./a" of a package for /Library is "./Library/a" of one for /.
        std::string where;
        std::optional<Items> installed[2];
        if (const auto x = infoOf(*a, "install-location"), y = infoOf(*b, "install-location"); a->payload && b->payload && x != y) {
            try {
                const auto rootA = installRoot(x), rootB = installRoot(y);
                if (rootA != rootB && a->payload->size() * rootA.size() + b->payload->size() * rootB.size() <= kMaxTexts) {
                    installed[0] = installedItems(*a->payload, rootA);
                    installed[1] = installedItems(*b->payload, rootB);
                    where = ", by the paths on the Mac";
                }
            } catch (const std::runtime_error&) {  // a bad one: as they are in the archive
            }
        }
        section(prefix + "Bom");
        if (a->bom != b->bom) line(a->bom ? '-' : '+', a->bom ? "removed" : "added");
        for (auto& [title, x, y] : {std::tuple("Payload" + where, where.empty() ? &a->payload : &installed[0], where.empty() ? &b->payload : &installed[1]),
                                    std::tuple(std::string("Scripts"), &a->scripts, &b->scripts)}) {
            section(prefix + title);
            static const Items none;
            if (x->has_value() != y->has_value()) line(*x ? '-' : '+', *x ? "removed" : "added");
            forBoth(*x ? **x : none, *y ? **y : none, [&](auto& key, const Item* i, const Item* j) { item(key, i, j); });
            // The lines of the scripts, after the list of what differs.
            if (!*x || !*y) continue;
            forBoth(**x, **y, [&, t = title](auto& key, const Item* i, const Item* j) {
                section(prefix + t + " " + key.first);
                if (i && j && i->text && j->text && isText(*i->text) && isText(*j->text)) lines(*i->text, *j->text);
            });
        }
    }

    void item(const std::pair<std::string, int>& key, const Item* a, const Item* b) {
        const std::string path = key.first + (key.second > 1 ? " (number " + std::to_string(key.second) + " with this path)" : "") + "  ";
        if (!a || !b) return line(a ? '-' : '+', path + describe(a ? *a : *b));
        if ((a->mode & 0170000) != (b->mode & 0170000)) return changed(path + describe(*a) + " -> " + describe(*b));
        std::string what;
        auto add = [&](const std::string& s) { what += (what.empty() ? "" : ", ") + s; };
        auto owner = [](const Item& i) { return std::to_string(i.uid) + ":" + std::to_string(i.gid); };
        if (a->mode != b->mode) add("mode " + octal(a->mode) + " -> " + octal(b->mode));
        if (owner(*a) != owner(*b)) add("owner " + owner(*a) + " -> " + owner(*b));
        if (a->isLink()) {
            if (a->content != b->content) add("target " + a->content + " -> " + b->content);
        } else if (a->size != b->size) {
            add("size " + bytes(a->size) + " -> " + bytes(b->size));
        } else if (a->content != b->content) {
            add("content");
        }
        if (!what.empty()) changed(path + what);
    }

    /// The differences of two texts, or that they differ when one is no text.
    void texts(const std::string& a, const std::string& b) {
        if (a == b) return;
        if (isText(a) && isText(b)) lines(a, b);
        else changed(a.size() == b.size() ? "content" : "size " + bytes(a.size()) + " -> " + bytes(b.size()));
    }

    void xmlTexts(const std::string& a, const std::string& b) {
        if (a == b) return;
        const auto x = elements(a), y = elements(b);
        if (!x || !y || !isText(*x) || !isText(*y)) texts(a, b);
        else if (*x != *y) lines(*x, *y);
        else changed("the same elements, written in another way (white space, comments, the order of attributes)");
    }

    /// The lines of `a` that are not in `b`, and those of `b` that are not in `a`, in their order.
    void lines(const std::string& a, const std::string& b) {
        if (a == b) return;
        const auto la = a.empty() ? std::vector<std::string>() : split(a, '\n'), lb = b.empty() ? std::vector<std::string>() : split(b, '\n');
        // The common lines at both ends first, so that the table below has only what changed.
        size_t head = 0, tail = 0;
        while (head < la.size() && head < lb.size() && la[head] == lb[head]) ++head;
        while (tail < la.size() - head && tail < lb.size() - head && la[la.size() - 1 - tail] == lb[lb.size() - 1 - tail]) ++tail;
        const size_t n = la.size() - head - tail, m = lb.size() - head - tail;
        const uint64_t size = uint64_t(n + 1) * (m + 1);
        if (size > kMaxPairs || size > pairs_)
            return changed(std::to_string(la.size()) + " lines -> " + std::to_string(lb.size()) + " lines, too many to compare one by one");
        pairs_ -= size;
        std::unordered_map<std::string_view, uint32_t> numbers;  // comparing numbers takes the same time for lines of any length
        auto numbered = [&](const std::vector<std::string>& all, size_t count) {
            std::vector<uint32_t> out;
            for (size_t i = head; i < head + count; ++i) out.push_back(numbers.emplace(all[i], uint32_t(numbers.size())).first->second);
            return out;
        };
        const auto x = numbered(la, n), y = numbered(lb, m);
        // The longest common subsequence of what is left from (i, j).
        std::vector<uint32_t> common(size_t(size), 0);
        auto at = [&](size_t i, size_t j) -> uint32_t& { return common[i * (m + 1) + j]; };
        for (size_t i = n; i-- > 0;)
            for (size_t j = m; j-- > 0;) at(i, j) = x[i] == y[j] ? at(i + 1, j + 1) + 1 : std::max(at(i + 1, j), at(i, j + 1));
        for (size_t i = 0, j = 0; i < n || j < m;) {
            if (i < n && j < m && x[i] == y[j]) ++i, ++j;
            else if (i < n && (j == m || at(i + 1, j) >= at(i, j + 1))) line('-', la[head + i++]);
            else line('+', lb[head + j++]);
        }
    }

    PackageDiff& out_;
    std::string title_;
    uint64_t pairs_ = kMaxAllPairs;
};

} // namespace

bool diffPackages(const std::string& oldPath, const std::string& newPath, PackageDiff& diff, Diagnostics& d) {
    auto read = [&](const std::string& path) -> std::optional<Snapshot> {
        try {
            return readSnapshot(path);
        } catch (const std::exception& e) {
            d.error("KOMPOU6020", path, std::string("cannot read the package: ") + e.what(),
                    "Give two complete installer packages (.pkg).");
            return std::nullopt;
        }
    };
    const auto a = read(oldPath), b = read(newPath);
    if (!a || !b) return false;
    Comparer(diff).packages(*a, *b);
    return true;
}

} // namespace kompou::pkg
