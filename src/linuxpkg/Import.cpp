#include "linuxpkg/Import.h"

#include "core/FileKind.h"
#include "core/OutputFolder.h"
#include "core/Text.h"
#include "core/TsText.h"
#include "core/Uuid.h"
#include "linuxpkg/Check.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/DebReader.h"
#include "linuxpkg/Folders.h"
#include "linuxpkg/Lower.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/RpmTags.h"
#include "linuxpkg/Tar.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <utility>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

namespace {

using ts::Js;

constexpr size_t kMaxItems = 1000000;         // files, links and folders
constexpr size_t kMaxPath = 4096;             // PATH_MAX of Linux
constexpr size_t kMaxPathBytes = 256u << 20;  // of their paths and the targets of the links, together
constexpr uint64_t kItemCost = 1024;          // what an item counts at least, for ImportOptions::maxFiles
constexpr size_t kMaxUnit = 1u << 20;         // a unit file of systemd

/// The package is none that this Kompou builds: `what` of it is different.
struct NotOfKompou {
    std::string what;
};

std::string parentOf(const std::string& path) { return path.substr(0, path.rfind('/')); }  // "/opt" -> ""
std::string nameOf(const std::string& path) { return path.substr(path.rfind('/') + 1); }

/// The script of the definition in one that linuxpkg/Scripts.cpp wrote, where it is the function `name`; "" without one. Its first
/// line comes back without options: they are the first command, `set -e`.
std::string scriptIn(const std::string& script, const std::string& name) {
    const std::string start = "#!/bin/sh\n# Written by Kompou.\nset -e\n" + name + "() (\nset +e\n", end = "\n)\n";
    // The last one: what Kompou writes after the function has none. The line feed before it can be that of `start`.
    const auto at = script.rfind(end);
    if (!startsWith(script, start) || at == std::string::npos || at + 1 < start.size()) return {};
    return "#!/bin/sh\n" + script.substr(start.size(), at + 1 - start.size());
}

/// An entry of the archive with the files.
struct Entry {
    std::string path;  // "/opt/example/bin/example"
    char kind = 'f';   // f file, d folder, l link
    uint32_t mode = 0;
    uint64_t size = 0;
    std::string link;
    std::string start;  // the first bytes of a file
    std::string text;   // of a unit file
};

class Importer {
public:
    Importer(const ImportOptions& o, ImportReport& r, Diagnostics& d) : opt(o), rep(r), diags(d), output(o.packagePath, d) {}

    bool run() {
        output.open(opt.outPath, opt.force);
        try {
            const auto size = fs::file_size(fs::u8path(opt.packagePath));
            budget = opt.maxGrowth && size > (UINT64_MAX - opt.maxFiles) / opt.maxGrowth ? UINT64_MAX : opt.maxFiles + size * opt.maxGrowth;
            left = budget;
            rep.rpm = fileKind(opt.packagePath) == FileKind::Rpm;
            if (rep.rpm) readRpmPackage();
            else readDebPackage();
            definition();
            // Nothing is written before this line.
            writeFiles();
            writeDefinition();
        } catch (const NotOfKompou& e) {
            diags.error("KOMPOU8001", opt.packagePath, "cannot import the package: it is not one that this Kompou builds (" + e.what + ")",
                        "Kompou imports .deb and .rpm files that Kompou built, by a version that writes them alike. Write the definition for\n"
                        "another one by hand, from the files that it installs (docs/linux.md).");
            return false;
        } catch (const std::exception& e) {
            const bool compression = std::string(e.what()).find("which Kompou does not read") != std::string::npos;
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot read the package: ") + e.what(),
                        compression ? "Kompou imports the .deb and .rpm files that it built, which are compressed with gzip. Write the definition for\n"
                                      "another one by hand, from the files that it installs (docs/linux.md)."
                                    : "Give the path of a .deb or .rpm that Kompou built. If it is one, the file is damaged.");
            return false;
        }
        return true;
    }

private:
    // ------------------------------------------------------------------ the archive with the files

    /// Checks an entry and adds it. `path` is as in the archive: "./opt/example".
    void begin(const std::string& path, char kind, uint32_t mode, uint64_t size, const std::string& link) {
        Entry e;
        if (!startsWith(path, "./") || !isInstallPath(path.substr(1))) throw std::runtime_error("a bad path: " + path);
        e.path = path.substr(1);
        if (e.path.size() > kMaxPath || link.size() > kMaxPath) throw std::runtime_error("a path that is too long: " + path);
        if (!seen.emplace(e.path, kind).second) throw std::runtime_error("an item that is there twice: " + path);
        e.kind = kind;
        e.mode = mode;
        e.size = size;
        e.link = link;
        pathBytes += path.size() + link.size();
        if (entries.size() >= kMaxItems || pathBytes > kMaxPathBytes) throw std::runtime_error("the package has too many files");
        if (left < kItemCost || left - kItemCost < size)
            throw std::runtime_error("its files would take more than " + std::to_string(budget >> 20) + " MB, far more than the package itself");
        left -= kItemCost + size;
        entries.push_back(std::move(e));
    }

    void data(const char* p, size_t n) {
        auto& e = entries.back();
        if (e.kind == 'l') e.link.append(p, n);
        if (e.kind != 'f') return;
        if (e.start.size() < 64) e.start.append(p, std::min(n, 64 - e.start.size()));
        if (parentOf(e.path) != kSystemUnitFolder) return;
        if (n > kMaxUnit - e.text.size()) throw std::runtime_error("the unit file " + e.path + " is larger than 1 MB");
        e.text.append(p, n);
    }

    /// The items of the product from the entries, as linuxpkg::lower makes them: with every folder above, the permissions by
    /// the content, and what is below /etc as configuration files. `config`: the configuration files of the package.
    void items(const std::set<std::string>& config) {
        std::map<std::string, Item> all;
        for (auto& e : entries) {
            Item item;
            item.path = e.path;
            item.directory = e.kind == 'd';
            item.link = e.link;
            item.size = e.kind == 'f' ? e.size : 0;
            item.mode = e.kind == 'd' ? 0755 : e.kind == 'l' ? 0777 : filePermissions(e.start);
            item.config = e.kind == 'f' && (startsWith(e.path, "/etc/") || config.count(e.path));
            if (item.mode != e.mode) throw NotOfKompou{"the permissions of " + e.path};
            if (item.config && !startsWith(e.path, "/etc/")) configFiles.push_back(e.path);
            all[e.path] = std::move(item);
            for (auto above = parentOf(e.path); !above.empty(); above = parentOf(above)) {
                if (auto it = seen.find(above); it != seen.end() && it->second != 'd') throw std::runtime_error("an item below a file or link: " + e.path);
                auto [it, added] = all.try_emplace(above);
                if (!added) break;
                it->second.path = above;
                it->second.directory = true;
                it->second.mode = 0755;
            }
        }
        for (auto& [path, item] : all) product.items.push_back(std::move(item));
        for (auto& e : entries)
            if (e.kind == 'f' && parentOf(e.path) == kSystemUnitFolder && isManagedUnit(nameOf(e.path), e.text)) product.units.push_back(nameOf(e.path));
        std::sort(product.units.begin(), product.units.end());
        if (!isPackageName(product.name) || !isVersion(product.version) || !isMaintainer(product.maintainer)) throw NotOfKompou{"the name, version or maintainer"};
        const auto expected = rep.rpm ? rpmItems(product) : product.items;
        if (!std::equal(expected.begin(), expected.end(), entries.begin(), entries.end(), [](auto& a, auto& b) { return a.path == b.path; }))
            throw NotOfKompou{"the folders, or the order of the files"};
    }

    /// The archives of Kompou are compressed with gzip, and a rebuild gives those bytes.
    static void requireGzip(Compression c) {
        if (c != Compression::Gzip) throw NotOfKompou{std::string("compressed with ") + compressionName(c)};
    }

    static ir::Platform platformOf(const std::string& name, const char* (*architecture)(ir::Platform)) {
        for (auto p : {ir::Platform::X64, ir::Platform::Arm64, ir::Platform::X86})
            if (name == architecture(p)) return p;
        throw NotOfKompou{"the processor " + name};
    }

    // ------------------------------------------------------------------ a .deb

    void readDebPackage() {
        const auto deb = readDeb(opt.packagePath);
        rep.time = deb.time;
        // The archive again, from what was read of it.
        sign::Sha256 found, again;
        bool top = false;
        TarWriter tar([&](const char* p, size_t n) { again.update(p, n); }, deb.time);
        const auto compression = readDebData(
            opt.packagePath, deb,
            [&](const TarEntry& e) {
                using Kind = TarEntry::Kind;
                if (e.kind == Kind::Special || e.kind == Kind::HardLink) throw NotOfKompou{"the kind of " + e.path};
                auto path = e.path;
                if (e.kind == Kind::Directory) {
                    tar.directory(path, e.mode);
                    if (path == "./") {
                        top = e.mode == 0755;
                        return;
                    }
                    if (path.back() == '/') path.pop_back();
                }
                begin(path, e.kind == Kind::Directory ? 'd' : e.kind == Kind::Link ? 'l' : 'f', e.mode, e.size, e.target);
                if (e.kind == Kind::Link) tar.link(path, e.target);
                if (e.kind == Kind::File) tar.fileHeader(path, e.mode, e.size);
            },
            [&](const char* p, size_t n) {
                data(p, n);
                tar.data(p, n);
            },
            [&] { tar.endFile(); }, [&](const char* p, size_t n) { found.update(p, n); });
        tar.finish();
        for (auto c : {deb.control.compression, compression}) requireGzip(c);
        if (found.hex() != again.hex() || !top) throw NotOfKompou{"the owners, times or order of the files"};

        auto text = [&](const char* name) {
            auto it = deb.controls.find(name);
            return it == deb.controls.end() ? std::string() : it->second;
        };
        const auto control = text("control");
        std::map<std::string, std::string> fields;
        std::string* last = nullptr;
        for (auto& line : split(control, '\n')) {
            if (startsWith(line, " ") && last) {
                *last += "\n" + (line == " ." ? std::string() : line.substr(1));
            } else if (auto colon = line.find(": "); colon != std::string::npos) {
                last = &fields[line.substr(0, colon)];
                *last = line.substr(colon + 2);
            }
        }
        auto& p = product;
        auto list = [&](const char* name) { return fields[name].empty() ? std::vector<std::string>() : split(replaceAll(fields[name], ", ", ","), ','); };
        p.name = fields["Package"];
        p.version = fields["Version"];
        p.platform = platformOf(fields["Architecture"], debArchitecture);
        p.maintainer = fields["Maintainer"];
        p.homepage = fields["Homepage"];
        const auto& description = fields["Description"];
        const auto end = std::min(description.find('\n'), description.size());
        p.summary = description.substr(0, end);
        if (end < description.size()) p.description = description.substr(end + 1);
        p.deb.depends = list("Depends");
        p.deb.recommends = list("Recommends");
        p.deb.conflicts = list("Conflicts");
        p.deb.replaces = list("Replaces");
        p.deb.section = fields["Section"];
        p.preinstall = scriptIn(text("preinst"), "preinstall");
        p.postinstall = scriptIn(text("postinst"), "postinstall");
        p.preremove = scriptIn(text("prerm"), "preremove");
        p.postremove = scriptIn(text("postrm"), "postremove");
        const auto config = split(text("conffiles"), '\n');
        items({config.begin(), config.end()});
        if (debControl(p) != control) throw NotOfKompou{"the control file"};
        if (debControlTar(p, deb.time) != deb.controlTar) throw NotOfKompou{"the scripts, or the list of the configuration files"};
        // Everything that the definition has to say is valid, or Kompou would not have built it.
        for (auto* relations : {&p.deb.depends, &p.deb.recommends, &p.deb.conflicts, &p.deb.replaces})
            for (auto& r : *relations)
                if (!isDebRelation(r)) throw NotOfKompou{"the relation " + r};
        manufacturer = p.maintainer.substr(0, p.maintainer.find(" <"));
        note("product.name, product.manufacturer and product.upgradeCode are not in a .deb: the definition has made-up values");
    }

    // ------------------------------------------------------------------ an .rpm

    static std::vector<std::string> relationsOf(const RpmHeader& h, const rpmtag::RelationTags& tags) {
        const auto names = h.stringValues(tags.name), versions = h.stringValues(tags.version);
        const auto flags = h.numbers(tags.flags);
        if (names.size() != versions.size() || names.size() != flags.size()) throw std::runtime_error("a damaged list of packages in the header");
        std::vector<std::string> out;
        for (size_t i = 0; i < names.size(); ++i) {
            if (flags[i] & (rpmtag::kFoundRequires | rpmtag::kInterpreter | rpmtag::kRpmlib)) continue;  // those that Kompou adds
            const std::string compare = std::string(flags[i] & rpmtag::kLess ? "<" : flags[i] & rpmtag::kGreater ? ">" : "") + (flags[i] & rpmtag::kEqual ? "=" : "");
            out.push_back(names[i] + (compare.empty() ? "" : " " + compare + " " + versions[i]));
            if (!parseRpmRelation(out.back())) throw NotOfKompou{"the relation " + out.back()};
        }
        return out;
    }

    void readRpmPackage() {
        using namespace rpmtag;
        const auto rpm = readRpm(opt.packagePath);
        const auto header = RpmHeader::parse(rpm.header, kHeaderRegion);
        if (!header) throw std::runtime_error("its header is damaged");
        const auto& h = *header;
        auto text = [&](uint32_t tag) {
            const auto values = h.stringValues(tag);
            return values.empty() ? std::string() : values[0];
        };
        const auto built = h.numbers(kBuildTime);
        if (built.size() != 1) throw NotOfKompou{"the time"};
        rep.time = int64_t(built[0]);

        RpmPayload payload;
        std::optional<sign::Sha256> digest;
        bool same = true;  // what the header does not have, and Kompou always writes alike
        const auto digests = readRpmPayload(
            opt.packagePath, rpm,
            [&](const CpioEntry& e) {
                if (!e.isDirectory() && !e.isLink() && !e.isFile()) throw NotOfKompou{"the kind of " + e.path};
                begin(e.path, e.isDirectory() ? 'd' : e.isLink() ? 'l' : 'f', e.mode & 07777, e.size, "");
                same = same && e.ino == entries.size() && e.nlink == (e.isDirectory() ? 2u : 1u) && !e.uid && !e.gid && e.dev == 1 && e.mtime == built[0];
                if (e.isFile()) digest.emplace();
                else digest.reset();
            },
            [&](const char* p, size_t n) {
                data(p, n);
                if (digest) digest->update(p, n);
            },
            [&] { payload.fileDigests.push_back(digest ? digest->hex() : std::string()); });
        if (const auto compressor = text(kPayloadCompressor); !compressor.empty() && compressor != compressionName(digests.compression))
            throw std::runtime_error("the payload is compressed with " + std::string(compressionName(digests.compression)) + ", and not as the header says");
        requireGzip(digests.compression);
        if (!same) throw NotOfKompou{"the owners, times or links of the files"};
        payload.digest = digests.compressed;
        payload.archiveDigest = digests.archive;

        auto& p = product;
        p.name = text(kName);
        p.version = text(kVersion);
        p.platform = platformOf(text(kArch), rpmArchitecture);
        p.vendor = manufacturer = text(kVendor);
        p.maintainer = text(kPackager);
        p.homepage = text(kUrl);
        p.summary = text(kSummary);
        if (const auto description = text(kDescription); description != p.summary) p.description = description;
        p.rpm.license = text(kLicense);
        p.rpm.requires_ = relationsOf(h, kRequires);
        p.rpm.recommends = relationsOf(h, kRecommends);
        p.rpm.conflicts = relationsOf(h, kConflicts);
        p.rpm.obsoletes = relationsOf(h, kObsoletes);
        const auto required = h.stringValues(kRequires.name);
        const auto flags = h.numbers(kRequires.flags);
        for (size_t i = 0; i < required.size(); ++i)
            if (flags[i] == kFoundRequires) p.libraries.push_back(required[i]);
        p.preinstall = scriptIn(text(kPreIn), "preinstall");
        p.postinstall = scriptIn(text(kPostIn), "postinstall");
        p.preremove = scriptIn(text(kPreUn), "preremove");
        p.postremove = scriptIn(text(kPostUn), "postremove");
        std::set<std::string> config;
        const auto fileFlags = h.numbers(kFileFlags);
        for (size_t i = 0; i < std::min(fileFlags.size(), entries.size()); ++i)
            if (fileFlags[i] & kConfig) config.insert(entries[i].path);
        items(config);
        if (manufacturer.empty() || rpmHeader(p, rpmItems(p), payload, rep.time) != rpm.header) throw NotOfKompou{"the header"};
        note("product.name and product.upgradeCode are not in an .rpm: the definition has made-up values");
        if (rpm.isSigned()) note("the package was signed: build with --signing to sign the rebuilt one (docs/linux.md#signing)");
    }

    // ------------------------------------------------------------------ the definition

    /// The id of the directory at `path`, made with the folders above it when needed.
    std::string directoryOf(const std::string& path) {
        if (auto it = directoryIds.find(path); it != directoryIds.end()) return it->second;
        const std::string target = rep.rpm ? "rpm" : "deb";
        for (auto& f : linuxFolders())
            if (folderPath(f, target, product.platform) == path) return directoryIds[path] = f.id;
        if (path.empty()) throw NotOfKompou{"a file that is below no folder of a definition"};
        const auto parent = directoryOf(parentOf(path));
        const auto base = toMsiIdentifier(nameOf(path)).substr(0, 60);
        auto id = base;
        while (findLinuxFolder(id) || !usedIds.insert(id).second) id = base + "_" + std::to_string(++lastNumber[base] + 1);
        directories.set(id, member({{"parent", Js::text(parent)}, {"name", Js::text(nameOf(path))}}));
        ++rep.directories;
        return directoryIds[path] = id;
    }

    static Js member(std::vector<std::pair<std::string, Js>> values) {
        Js o = Js::object();
        for (auto& [key, value] : values) o.set(key, std::move(value));
        return o;
    }

    static Js listOf(const std::vector<std::string>& texts) {
        Js list = Js::array();
        for (auto& t : texts) list.push(Js::text(t));
        return list;
    }

    /// A link that linux.links can have. The others, with a relative target, come back as links in files/.
    static bool isPlainLink(const Entry& e) { return e.kind == 'l' && isInstallPath(e.link); }

    void definition() {
        auto& p = product;
        std::set<std::string> parents;
        for (auto& e : entries) parents.insert(parentOf(e.path));
        std::map<std::string, std::vector<std::string>> byFolder;
        Js links = Js::object();
        for (auto& e : entries) {
            if (e.kind == 'd') {
                if (!parents.count(e.path)) byFolder[e.path];  // the others are made for what is in them
                continue;
            }
            if (isPlainLink(e)) {
                links.set(e.path, Js::text(e.link));
                ++rep.links;
                continue;
            }
            if (e.kind == 'l' && !linkStaysBelow(e.path, e.link)) throw std::runtime_error("a symbolic link that leads out of the package: " + e.path + " -> " + e.link);
            output.checkPath("files" + e.path, e.kind == 'l');
            byFolder[parentOf(e.path)].push_back(e.path);
            ++(e.kind == 'l' ? rep.links : rep.files);
        }
        Js components = Js::object(true);
        for (auto& [folder, files] : byFolder) {
            const auto id = directoryOf(folder);
            Js c = Js::object();
            c.set("directory", Js::text(id));
            c.set("feature", Js::text("Main"));
            if (!files.empty()) {
                Js list = Js::array(true);
                for (auto& f : files) list.push(member({{"source", Js::text("files" + f)}}));
                c.set("files", list);
                c.multiline = true;
            }
            components.set(id, c);  // one for each directory: their ids are different
            ++rep.components;
        }

        Js prod = Js::object(true);
        const std::string kind = rep.rpm ? "an .rpm" : "a .deb";
        prod.set("name", Js::text(p.name), "Not in " + kind + ": this is the name of the package.");
        prod.set("manufacturer", Js::text(manufacturer), rep.rpm ? "" : "Not in a .deb: this is the name of the maintainer.");
        // product.version has numbers alone; linux.version is there for the rest, such as "2.0.0~beta1".
        auto numbers = p.version.substr(0, p.version.find_first_not_of("0123456789."));
        while (!numbers.empty() && numbers.back() == '.') numbers.pop_back();
        prod.set("version", Js::text(numbers));
        prod.set("upgradeCode", Js::text(formatGuid(uuidV5(kKompouNamespace, "kompou import upgradeCode " + p.name))),
                 "Not in " + kind + ": made from the name of the package. Use the UpgradeCode of the product's .msi when it has one.");
        if (p.platform != ir::Platform::X64) prod.set("platform", Js::text(p.platform == ir::Platform::Arm64 ? "arm64" : "x86"));
        root.set("product", prod);
        if (!directories.empty()) root.set("directories", directories);
        root.set("features", member({{"Main", member({{"title", Js::text(p.name)}})}}));
        if (!components.empty()) {
            root.set("components", components, "One component per folder: " + kind + " has no components, and they do not change it.");
            note("the components are one per folder: " + kind + " has none");
        }

        Js linux_ = Js::object(true);
        auto set = [&](const char* key, const std::string& value) {
            if (!value.empty()) linux_.set(key, Js::text(value));
        };
        set("packageName", p.name);
        if (numbers != p.version) set("version", p.version);
        set("maintainer", p.maintainer);
        set("summary", p.summary);
        set("description", p.description);
        set("homepage", p.homepage);
        if (!links.empty()) linux_.set("links", links);
        if (!configFiles.empty()) linux_.set("configFiles", listOf(configFiles));
        const std::pair<const char*, const std::string&> scripts[] = {
            {"preinstall", p.preinstall}, {"postinstall", p.postinstall}, {"preremove", p.preremove}, {"postremove", p.postremove}};
        for (auto& [name, text] : scripts) {
            if (text.empty()) continue;
            const auto path = std::string("linux/") + name;
            output.add(path, text, true);
            set(name, path);
        }
        Js format = Js::object();
        auto relations = [&](const char* key, const std::vector<std::string>& list) {
            if (!list.empty()) format.set(key, listOf(list));
        };
        if (rep.rpm) {
            format.set("license", Js::text(p.rpm.license));
            relations("requires", p.rpm.requires_);
            relations("recommends", p.rpm.recommends);
            relations("conflicts", p.rpm.conflicts);
            relations("obsoletes", p.rpm.obsoletes);
        } else {
            relations("depends", p.deb.depends);
            relations("recommends", p.deb.recommends);
            relations("conflicts", p.deb.conflicts);
            relations("replaces", p.deb.replaces);
            if (!p.deb.section.empty()) format.set("section", Js::text(p.deb.section));
        }
        if (!format.empty()) linux_.set(rep.rpm ? "rpm" : "deb", format);
        root.set("linux", linux_);
    }

    void note(const std::string& n) { rep.notes.push_back(n); }

    // ------------------------------------------------------------------ the output

    void writeFiles() {
        std::vector<OutputFolder::Item> paths;
        std::vector<std::pair<std::string, std::string>> links;
        for (auto& e : entries) {
            if (e.kind == 'd' || isPlainLink(e)) continue;
            paths.push_back({"files" + e.path, e.kind == 'l'});
            if (e.kind == 'l') links.emplace_back(paths.back().path, e.link);
        }
        output.prepare(paths);
        size_t next = 0;
        const Entry* now = nullptr;
        std::ofstream file;
        auto start = [&](const std::string& path, bool isFile, uint64_t size) {
            now = next < entries.size() ? &entries[next++] : nullptr;
            if (!now || path != "." + now->path || isFile != (now->kind == 'f') || (isFile && size != now->size))
                throw std::runtime_error("it changed while it was read");  // what was checked is another package
            if (isFile) file = output.create("files" + now->path);
        };
        auto write = [&](const char* p, size_t n) {
            if (now && now->kind == 'f' && !file.write(p, std::streamsize(n))) output.cannotWrite("files" + now->path);
        };
        auto end = [&] {
            if (now && now->kind == 'f') output.close(file, "files" + now->path, now->mode & 0111);
        };
        if (rep.rpm) {
            readRpmPayload(opt.packagePath, readRpm(opt.packagePath), [&](const CpioEntry& e) { start(e.path, e.isFile(), e.size); }, write, end);
        } else {
            readDebData(
                opt.packagePath, readDeb(opt.packagePath),
                [&](const TarEntry& e) {
                    if (e.path == "./") return;
                    start(e.kind == TarEntry::Kind::Directory && e.path.back() == '/' ? e.path.substr(0, e.path.size() - 1) : e.path, e.kind == TarEntry::Kind::File, e.size);
                },
                write, end);
        }
        output.makeLinks(links);
    }

    void writeDefinition() {
        const std::string target = rep.rpm ? "rpm" : "deb";
        std::string text = "// Imported from " + commentText(fs::u8path(opt.packagePath).filename().u8string()) + " by `kompou import` (Kompou " + KOMPOU_VERSION + ").\n//\n" +
                           "// Built again with the time of the original in the environment (SOURCE_DATE_EPOCH=" + std::to_string(rep.time) + "),\n" +
                           "// it gives the same bytes, but for what is listed below:\n" +
                           "//   kompou build " + commentText(output.definition().filename().u8string()) + " --target " + target + " -o rebuilt." + target + "\n" +
                           "//\n// Not carried over exactly:\n";
        for (auto& n : rep.notes) text += "//   - " + commentText(n) + "\n";
        output.writeDefinition(text + "import { defineProduct } from \"kompou\";\n\nexport default defineProduct(" + ts::renderJs(root, 0, 30) + ");\n");
    }

    const ImportOptions& opt;
    ImportReport& rep;
    Diagnostics& diags;
    OutputFolder output;
    uint64_t budget = 0, left = 0;  // what the files may take (ImportOptions::maxFiles), and what is left of it

    std::vector<Entry> entries;
    std::map<std::string, char> seen;  // the kind of each path
    size_t pathBytes = 0;
    Product product;
    std::string manufacturer;
    std::vector<std::string> configFiles;  // those that are not below /etc

    std::map<std::string, std::string> directoryIds;  // path -> id
    std::set<std::string> usedIds;
    std::map<std::string, size_t> lastNumber;  // the start of an id -> the last number added to it
    Js directories = Js::object(true), root = Js::object(true);
};

} // namespace

bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags) {
    try {
        return Importer(opt, report, diags).run() && !diags.hasErrors();
    } catch (const OutputFolder::Refused&) {
        return false;
    } catch (const std::exception& e) {  // the output folder
        diags.error("KOMPOU8004", opt.outPath, e.what(), "Check the output folder.");
        return false;
    }
}

} // namespace kompou::linuxpkg
