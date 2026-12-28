#include "linuxpkg/Compare.h"

#include "core/FileKind.h"
#include "core/Text.h"
#include "linuxpkg/DebReader.h"
#include "linuxpkg/OtherTools.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/RpmTags.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <climits>
#include <cstdio>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>
#include <vector>

namespace kompou::linuxpkg {

namespace {

/// A file, folder or link of a package.
struct Item {
    char kind = 'f';  // kindOf (linuxpkg/OtherTools.h)
    uint32_t mode = 0;
    std::string owner;  // "user:group"
    uint64_t size = 0;
    std::string content;  // of a file: the SHA-256 of its data; of a link: its target
    std::string sameAs;   // the first path of the file, when this is another name of it (a hard link)
    // Of an .rpm:
    uint32_t flags = 0;
    std::string capabilities;
    bool missing = false;  // the header names it, and the payload does not have it
};

/// By path. One that is there again has the next number, so that an archive cannot hide an item behind another.
using Items = std::map<std::pair<std::string, int>, Item>;

struct Script {
    std::string text, program, options;
};

/// What is compared of a package.
struct Snapshot {
    bool rpm = false;
    std::vector<std::string> archive;           // how each part is stored
    std::map<std::string, bool> parts;          // of a .deb: those that dpkg does not read
    bool isSigned = false;
    std::map<std::string, std::string> fields;  // the texts of the control file or the header
    std::map<std::string, bool> lists;          // "Depends: libc6 (>= 2.34)", "conffiles: /etc/example.conf"
    std::map<std::string, Script> scripts;
    Items items;
};

/// Words of `s` with single spaces between them.
std::string words(const std::string& s) {
    std::string out;
    for (auto& word : split(replaceAll(replaceAll(s, "\n", " "), "\t", " "), ' '))
        if (!word.empty()) out += (out.empty() ? "" : " ") + word;
    return out;
}

/// The last item with this path, or null.
Item* find(Items& items, const std::string& path) {
    auto it = items.upper_bound({path, INT_MAX});
    return it != items.begin() && std::prev(it)->first.first == path ? &std::prev(it)->second : nullptr;
}

Item& add(Items& items, const std::string& path, DiffBudget& budget, uint64_t more) {
    budget.takeItem(path.size() + more);
    budget.takeData(DiffBudget::kItemCost);
    auto it = items.upper_bound({path, INT_MAX});
    const int number = it != items.begin() && std::prev(it)->first.first == path ? std::prev(it)->first.second + 1 : 1;
    return items[{path, number}];
}

// ------------------------------------------------------------------ reading

void readDebSnapshot(const std::string& path, Snapshot& s, DiffBudget& budget) {
    const auto deb = readDeb(path);
    s.archive = {deb.control.name, deb.data.name};
    for (auto& name : deb.others) s.parts[name] = true;
    static const std::set<std::string> relations = {"pre-depends", "depends", "recommends", "suggests", "enhances", "breaks", "conflicts", "replaces", "provides", "built-using"};
    for (auto& [name, bytes] : deb.controls) {
        if (name == "control") {
            for (auto& [key, field] : debFields(bytes)) {
                // One name for all ways to write it: "Pre-Depends".
                std::string shownName = key;
                for (size_t i = 0; i < key.size(); ++i)
                    if (key[i] >= 'a' && key[i] <= 'z' && (!i || key[i - 1] == '-')) shownName[i] = char(key[i] - 'a' + 'A');
                if (!relations.count(key)) {
                    s.fields[shownName] = field.second;
                    continue;
                }
                for (auto& relation : split(field.second, ','))
                    if (const auto r = words(relation); !r.empty()) s.lists[shownName + ": " + r] = true;
            }
        } else if (name == "conffiles" || name == "triggers") {
            for (auto& line : split(bytes, '\n'))
                if (const auto w = words(line); !w.empty() && w[0] != '#') s.lists[name + ": " + w] = true;
        } else if (name == "md5sums") {
            s.lists["a list of MD5 sums (md5sums)"] = true;
        } else {
            s.scripts[name].text = bytes;
        }
    }

    Item* item = nullptr;
    sign::Sha256 hash;
    std::map<std::string, std::vector<Item*>> others;  // the other names of a file, by the one that the archive has first
    std::map<Item*, std::string> firstOf;
    std::map<const Item*, std::string> pathOf;
    readDebData(
        path, deb,
        [&](const TarEntry& e) {
            using Kind = TarEntry::Kind;
            const auto installed = installedPath(e.path);
            item = nullptr;
            if (installed == "/") return;
            const Item* data = nullptr;
            std::string first;
            if (e.kind == Kind::HardLink) {
                const auto target = installedPath(e.target);
                Item* to = find(s.items, target);
                if (!to || to->kind != 'f') throw std::runtime_error("a hard link to nothing: " + e.path + " -> " + e.target);
                auto it = firstOf.find(to);
                first = it == firstOf.end() ? target : it->second;
                data = to;
            }
            budget.takeData(e.size);
            item = &add(s.items, installed, budget, e.target.size());
            item->kind = e.kind == Kind::Directory ? 'd' : e.kind == Kind::Link ? 'l' : e.kind == Kind::Special ? e.device : 'f';
            item->mode = e.mode;
            item->owner = ownerOf(e);
            if (data) {
                item->size = data->size;
                item->content = data->content;
                firstOf[item] = first;
                others[first].push_back(item);
                pathOf[item] = installed;
                item = nullptr;
                return;
            }
            item->size = e.size;
            if (e.kind == Kind::Link) item->content = e.target;
            hash = sign::Sha256();
        },
        [&](const char* p, size_t n) { hash.update(p, n); },
        [&] {
            if (item && item->kind == 'f') item->content = hash.hex();
        });
    // The first one by its name, because the order in the archive says nothing.
    for (auto& [first, names] : others) {
        std::string least = first;
        for (auto* i : names) least = std::min(least, pathOf[i]);
        for (auto* i : names)
            if (pathOf[i] != least) i->sameAs = least;
        if (first != least)
            if (Item* i = find(s.items, first)) i->sameAs = least;
    }
}

/// "Requires(post): systemd". The version of the package itself becomes words where rpmbuild writes it into each package.
std::string shown(const std::string& kind, const RpmRelationEntry& r, const std::string& name, const std::string& version) {
    using namespace rpmtag;
    std::string flags;
    for (auto& [flag, word] : kRelationFlagNames)
        if (r.flags & flag) flags += (flags.empty() ? "" : ",") + std::string(word);
    const bool own = r.name == name || startsWith(r.name, name + "(") || r.name == "config(" + name + ")";
    const bool same = own && r.version == version && (r.flags & (kLess | kGreater | kEqual)) == kEqual;
    return kind + (flags.empty() ? "" : "(" + flags + ")") + ": " + (same ? r.name + " = the version of the package" : r.text);
}

void readRpmSnapshot(const std::string& path, Snapshot& s, DiffBudget& budget) {
    using namespace rpmtag;
    const auto rpm = readRpm(path);
    const auto header = RpmHeader::parse(rpm.header, kHeaderRegion);
    if (!header) throw std::runtime_error("its header is damaged");
    const auto& h = *header;
    s.rpm = true;
    s.isSigned = rpm.isSigned();
    const std::pair<const char*, uint32_t> texts[] = {
        {"Name", kName}, {"Version", kVersion}, {"Release", kRelease}, {"Summary", kSummary}, {"Description", kDescription}, {"Vendor", kVendor}, {"License", kLicense},
        {"Packager", kPackager}, {"Group", kGroup}, {"URL", kUrl}, {"OS", kOs}, {"Architecture", kArch}};
    for (auto& [name, tag] : texts)
        if (const auto values = h.stringValues(tag); !values.empty() && !values[0].empty()) s.fields[name] = values[0];
    if (const auto epoch = h.numbers(kEpoch); !epoch.empty()) s.fields["Epoch"] = std::to_string(epoch[0]);

    const auto version = (s.fields.count("Epoch") ? s.fields["Epoch"] + ":" : "") + s.fields["Version"] + "-" + s.fields["Release"];
    const std::pair<const char*, const RelationTags&> relations[] = {
        {"Provides", kProvides}, {"Requires", kRequires}, {"Recommends", kRecommends}, {"Suggests", kSuggests}, {"Supplements", kSupplements}, {"Enhances", kEnhances},
        {"Conflicts", kConflicts}, {"Obsoletes", kObsoletes}, {"OrderWithRequires", kOrder}};
    for (auto& [kind, tags] : relations)
        for (auto& r : rpmRelations(h, tags)) s.lists[shown(kind, r, s.fields["Name"], version)] = true;
    for (auto& t : rpmTriggers(h)) s.lists[shown(t.script, t.on, s.fields["Name"], version)] = true;
    for (auto& prefix : h.stringValues(kPrefixes)) s.lists["Prefix: " + prefix] = true;
    for (auto& script : rpmScripts(h)) s.scripts[script.name] = {script.text, script.program, script.options};

    // The data is in the payload, and the rest in the header, which is what rpm follows.
    struct File {
        uint64_t size = 0;
        std::string content, link;
        char kind = 'f';
        bool used = false;
    };
    std::map<std::string, File> files;
    std::map<std::pair<uint64_t, uint64_t>, std::vector<std::string>> several;  // the names of each file that has several
    File* file = nullptr;
    sign::Sha256 hash;
    const auto digests = readRpmPayload(
        path, rpm,
        [&](const CpioEntry& e) {
            const auto installed = installedPath(e.path);
            file = nullptr;
            if (installed == "/") return;
            budget.takeItem(installed.size() + (e.isLink() ? e.size : 0));
            budget.takeData(e.size);
            const auto [it, added] = files.try_emplace(installed);
            if (!added) throw std::runtime_error("an item that is there twice: " + e.path);
            file = &it->second;
            file->size = e.size;
            file->kind = kindOf(e.mode);
            if (e.isFile() && e.nlink > 1) several[{e.dev, e.ino}].push_back(installed);
            hash = sign::Sha256();
        },
        [&](const char* p, size_t n) {
            hash.update(p, n);
            if (file && file->kind == 'l') file->link.append(p, n);
        },
        [&] {
            if (file && file->kind == 'f') file->content = hash.hex();
        });
    checkRpmPayload(h, digests);
    s.archive = {std::string(h.has(kSourceRpm) ? "a package to install" : "a source package"), std::string("the payload compressed with ") + compressionName(digests.compression)};
    std::map<std::string, std::string> sameAs;
    for (auto& [key, names] : several) {
        // The data comes with one of the names.
        const File* data = nullptr;
        for (auto& name : names)
            if (files[name].size) data = &files[name];
        std::sort(names.begin(), names.end());
        for (auto& name : names) {
            if (auto& f = files[name]; data && !f.size) f.size = data->size, f.content = data->content;
            if (name != names[0]) sameAs[name] = names[0];
        }
    }
    for (auto& f : rpmFiles(h)) {
        const auto installed = installedPath(f.path);
        auto& item = add(s.items, installed, budget, f.link.size());
        item.kind = kindOf(f.mode);
        item.mode = f.mode & 07777;
        item.owner = f.owner;
        item.flags = f.flags;
        item.capabilities = f.capabilities;
        if (item.kind == 'f') item.size = f.size;
        if (item.kind == 'l') item.content = f.link;
        auto it = files.find(installed);
        item.missing = it == files.end() && !(f.flags & kGhost);
        if (it == files.end()) continue;
        it->second.used = true;
        if (it->second.kind != item.kind || (item.kind == 'f' && it->second.size != f.size) || (item.kind == 'l' && it->second.link != f.link))
            throw std::runtime_error("its files are not those of its header: " + f.path);
        if (item.kind != 'f') continue;
        item.content = it->second.content;
        if (auto same = sameAs.find(installed); same != sameAs.end()) item.sameAs = same->second;
    }
    for (auto& [name, f] : files)
        if (!f.used) throw std::runtime_error("its files are not those of its header: " + name);
}

// ------------------------------------------------------------------ the comparison

std::string octal(uint32_t mode) {
    char b[16];
    std::snprintf(b, sizeof b, "%04o", mode & 07777);
    return b;
}

/// The flags of a file that matter to who installs it, as a spec file calls them: "config noreplace".
std::string flagNames(uint32_t flags) {
    std::string out;
    for (auto& [flag, name] : rpmtag::kFileFlagNames)
        if (flags & flag) out += (out.empty() ? "" : " ") + std::string(name);
    return out;
}

std::string describe(const Item& i) {
    static const std::map<char, const char*> kinds = {{'f', "file"}, {'d', "folder"}, {'l', "link"}, {'c', "character device"}, {'b', "block device"}, {'p', "pipe"}, {'s', "special file"}};
    const std::string kind = kinds.at(i.kind);
    std::string out = kind + " " + octal(i.mode) + " " + i.owner + (i.kind == 'l' ? " -> " + i.content : i.kind == 'f' ? ", " + byteCount(i.size) : "");
    if (!i.sameAs.empty()) out += ", another name of " + i.sameAs;
    if (const auto flags = flagNames(i.flags); !flags.empty()) out += ", " + flags;
    if (!i.capabilities.empty()) out += ", " + i.capabilities;
    return out + (i.missing ? ", not in the payload" : "");
}

class Comparer : private DiffWriter {
public:
    using DiffWriter::DiffWriter;

    void packages(const Snapshot& a, const Snapshot& b) {
        section("archive");
        for (size_t i = 0; i < std::min(a.archive.size(), b.archive.size()); ++i)
            if (a.archive[i] != b.archive[i]) changed(a.archive[i] + " -> " + b.archive[i]);
        forBoth(a.parts, b.parts, [&](const std::string& name, auto* x, auto* y) {
            if (!x || !y) line(x ? '-' : '+', name);
        });
        section("signature");
        if (a.isSigned != b.isSigned) changed(a.isSigned ? "signed -> not signed" : "not signed -> signed");
        const std::string title = a.rpm ? "header" : "control";
        section(title);
        auto isLong = [](const std::string& s) { return s.find('\n') != std::string::npos; };
        forBoth(a.fields, b.fields, [&](const std::string& name, auto* x, auto* y) {
            const std::string none, &from = x ? *x : none, &to = y ? *y : none;
            if (from == to || isLong(from) || isLong(to)) return;
            if (from.empty() || to.empty()) line(to.empty() ? '-' : '+', name + ": " + from + to);
            else changed(name + ": " + from + " -> " + to);
        });
        forBoth(a.lists, b.lists, [&](const std::string& entry, auto* x, auto* y) {
            if (!x || !y) line(x ? '-' : '+', entry);
        });
        forBoth(a.fields, b.fields, [&](const std::string& name, auto* x, auto* y) {
            const std::string none, &from = x ? *x : none, &to = y ? *y : none;
            section(title + ", " + name);
            if (isLong(from) || isLong(to)) texts(from, to);
        });
        forBoth(a.scripts, b.scripts, [&](const std::string& name, const Script* x, const Script* y) {
            section("script " + name);
            if (!x || !y) return line(x ? '-' : '+', (x ? "removed, " : "added, ") + byteCount((x ? x : y)->text.size()) + (a.rpm ? ", run by " + (x ? x : y)->program : "") +
                                                      ((x ? x : y)->options.empty() ? "" : ", " + (x ? x : y)->options));
            if (x->program != y->program) changed("run by " + x->program + " -> " + y->program);
            if (x->options != y->options) changed("flags " + (x->options.empty() ? "none" : x->options) + " -> " + (y->options.empty() ? "none" : y->options));
            texts(x->text, y->text);
        });
        section("files");
        forBoth(a.items, b.items, [&](auto& key, const Item* x, const Item* y) { item(key, x, y); });
        finish();
    }

private:
    void item(const std::pair<std::string, int>& key, const Item* a, const Item* b) {
        const std::string path = key.first + (key.second > 1 ? " (number " + std::to_string(key.second) + " with this path)" : "") + "  ";
        if (!a || !b) return line(a ? '-' : '+', path + describe(a ? *a : *b));
        if (a->kind != b->kind) return changed(path + describe(*a) + " -> " + describe(*b));
        std::string what;
        auto add = [&](const std::string& s) { what += (what.empty() ? "" : ", ") + s; };
        auto change = [&](const std::string& name, const std::string& from, const std::string& to, const std::string& none) {
            if (from != to) add(name + (from.empty() ? none : from) + " -> " + (to.empty() ? none : to));
        };
        change("mode ", octal(a->mode), octal(b->mode), "");
        change("owner ", a->owner, b->owner, "");
        if (a->kind == 'l') change("target ", a->content, b->content, "(none)");
        else if (a->size != b->size) add("size " + byteCount(a->size) + " -> " + byteCount(b->size));
        else if (a->content != b->content && !a->content.empty() && !b->content.empty()) add("content");
        change("another name of ", a->sameAs, b->sameAs, "none");
        change("flags ", flagNames(a->flags), flagNames(b->flags), "none");
        change("capabilities ", a->capabilities, b->capabilities, "none");
        if (a->missing != b->missing) add(a->missing ? "not in the payload -> in the payload" : "in the payload -> not in the payload");
        if (!what.empty()) changed(path + what);
    }
};

} // namespace

bool diffPackages(const std::string& oldPath, const std::string& newPath, PackageDiff& diff, Diagnostics& d) {
    auto read = [&](const std::string& path) -> std::optional<Snapshot> {
        try {
            Snapshot s;
            DiffBudget budget(path);
            if (fileKind(path) == FileKind::Rpm) readRpmSnapshot(path, s, budget);
            else readDebSnapshot(path, s, budget);
            return s;
        } catch (const std::exception& e) {
            d.error("KOMPOU6020", path, std::string("cannot read the package: ") + e.what(),
                    "Give two complete packages, both .deb or both .rpm, that are compressed with gzip, xz or zstd.");
            return std::nullopt;
        }
    };
    const auto a = read(oldPath), b = read(newPath);
    if (!a || !b) return false;
    Comparer(diff).packages(*a, *b);
    return true;
}

} // namespace kompou::linuxpkg
