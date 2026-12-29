#include "pkg/Compare.h"

#include "core/Sha1.h"
#include "core/Text.h"
#include "core/Xml.h"
#include "pkg/OtherTools.h"
#include "pkg/Read.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <tuple>
#include <utility>
#include <vector>

namespace kompou::pkg {

namespace {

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

Items readItems(const XarArchive& xar, const XarEntry& entry, bool texts, DiffBudget& budget) {
    Items items;
    Item* item = nullptr;
    Sha1 hash;
    budget.takeData(std::max(entry.length, entry.size));
    readArchived(
        xar, entry,
        [&](const CpioEntry& e) {
            budget.takeItem(e.path.size() + (e.isLink() ? e.size : 0));
            budget.takeData(DiffBudget::kItemCost);
            budget.takeData(e.size);
            auto last = items.upper_bound({e.path, INT_MAX});
            const int number = last != items.begin() && std::prev(last)->first.first == e.path ? std::prev(last)->first.second + 1 : 1;
            item = &items[{e.path, number}];
            item->mode = e.mode;
            item->uid = e.uid;
            item->gid = e.gid;
            item->size = e.size;
            if (texts && e.isFile() && e.size <= kMaxDiffText && e.size <= budget.texts) {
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
    DiffBudget budget(path);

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

/// Writes `n` with one element per line; whether it stays below kMaxDiffText. A text of several lines, a script most often, is not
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
    return out.size() <= kMaxDiffText;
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

std::string octal(uint32_t mode) {
    char b[16];
    std::snprintf(b, sizeof b, "%04o", mode & 07777);
    return b;
}

std::string describe(const Item& i) {
    const std::string kind = i.is(0100000) ? "file" : i.is(0040000) ? "folder" : i.isLink() ? "link" : "special file";
    return kind + " " + octal(i.mode) + " " + std::to_string(i.uid) + ":" + std::to_string(i.gid) +
           (i.isLink() ? " -> " + i.content : i.is(0100000) ? ", " + byteCount(i.size) : "");
}

// ------------------------------------------------------------------ the comparison

class Comparer : private DiffWriter {
public:
    using DiffWriter::DiffWriter;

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
            if (!x) line('+', "added, " + byteCount((*y)->size()));
            else if (!y) line('-', "removed, " + byteCount((*x)->size()));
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
        finish();
    }

private:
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
            line(a ? '-' : '+', std::string(a ? "removed" : "added") + ", " + counted(c.payload ? c.payload->size() : 0, "item") + " in its Payload");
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
                if (rootA != rootB && a->payload->size() * rootA.size() + b->payload->size() * rootB.size() <= DiffBudget::kMaxTexts) {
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
                if (i && j && i->text && j->text && isDiffText(*i->text) && isDiffText(*j->text)) lines(*i->text, *j->text);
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
            add("size " + byteCount(a->size) + " -> " + byteCount(b->size));
        } else if (a->content != b->content) {
            add("content");
        }
        if (!what.empty()) changed(path + what);
    }

    void xmlTexts(const std::string& a, const std::string& b) {
        if (a == b) return;
        const auto x = elements(a), y = elements(b);
        if (!x || !y || !isDiffText(*x) || !isDiffText(*y)) texts(a, b);
        else if (*x != *y) lines(*x, *y);
        else changed("the same elements, written in another way (white space, comments, the order of attributes)");
    }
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
