#include "linuxpkg/Import.h"

#include "core/Compress.h"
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
#include "linuxpkg/OtherTools.h"
#include "linuxpkg/Output.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/RpmTags.h"
#include "linuxpkg/Tar.h"
#include "msi/Lower.h"
#include "pkg/Folders.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <optional>
#include <set>
#include <stdexcept>
#include <string_view>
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
constexpr uint64_t kMaxLinkSteps = 1u << 29;  // the characters of the paths and targets looked up to follow links

/// The package is none that this Kompou builds: `what` of it is different. It is read again as one of another tool.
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

/// A path of a system whose /bin and /lib are folders of their own, where it is in the merged /usr of linuxpkg/Folders.h.
std::string merged(const std::string& path) {
    const auto top = std::string_view(path).substr(0, path.find('/', 1));
    for (const char* folder : {"/bin", "/lib", "/lib32", "/lib64", "/sbin"})
        if (top == folder) return "/usr" + path;
    return path;
}

/// What the link at `path` leads to, as a path without "." and "..": "" for the root.
std::string targetOf(const std::string& path, const std::string& link) {
    std::vector<std::string> names;
    for (auto& name : split(startsWith(link, "/") ? link : parentOf(path) + "/" + link, '/')) {
        if (name.empty() || name == ".") continue;
        if (name != "..") names.push_back(name);
        else if (!names.empty()) names.pop_back();
    }
    std::string out;
    for (auto& name : names) out += "/" + name;
    return out;
}

/// An entry of the archive with the files.
struct Entry {
    std::string path;  // "/opt/example/bin/example"
    char kind = 'f';   // f file, d folder, l link, h another name of a file (a hard link), s another kind
    uint32_t mode = 0;
    uint64_t size = 0;
    std::string link;
    std::string start;  // the first bytes of a file
    std::string text;   // of a unit file

    // Of a package of another tool:
    std::string moved;     // where the definition has it when that is not `path`
    std::string owner;     // "user:group", "" for root:root
    bool leftOut = false;  // it is not in the definition
    size_t data = 0;       // of h: the entry that has the data

    const std::string& place() const { return moved.empty() ? path : moved; }
    bool isFile() const { return kind == 'f' || kind == 'h'; }
};

class Importer {
public:
    /// `otherTool`: "" to read a package of Kompou, or why this one is none.
    Importer(const ImportOptions& o, ImportReport& r, Diagnostics& d, const std::string& otherTool) : opt(o), rep(r), diags(d), output(o.packagePath, d) {
        rep = {};
        rep.otherTool = otherTool;
    }

    /// Throws NotOfKompou, before anything is written, when the package is not what it is read as.
    bool run() {
        output.open(opt.outPath, opt.force);
        try {
            const auto size = fs::file_size(fs::u8path(opt.packagePath));
            budget = opt.maxGrowth && size > (UINT64_MAX - opt.maxFiles) / opt.maxGrowth ? UINT64_MAX : opt.maxFiles + size * opt.maxGrowth;
            left = budget;
            rep.rpm = fileKind(opt.packagePath) == FileKind::Rpm;
            if (!rep.otherTool.empty()) readOtherPackage();
            else if (rep.rpm) readRpmPackage();
            else readDebPackage();
            definition();
            if (!rep.otherTool.empty()) warnings();
            // Nothing is written before this line.
            writeFiles();
            writeDefinition();
        } catch (const Unsupported& e) {
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot import the package: ") + e.what(),
                        "No definition can build such a package (docs/linux.md#importing-a-package-of-another-tool).");
            return false;
        } catch (const std::exception& e) {
            const bool compression = std::string(e.what()).find("which Kompou does not read") != std::string::npos;
            diags.error("KOMPOU8001", opt.packagePath, std::string("cannot read the package: ") + e.what(),
                        compression ? "Kompou reads packages that are compressed with gzip, xz or zstd. Build this one again with one of them, or write\n"
                                      "the definition by hand, from the files that it installs (docs/linux.md)."
                                    : "Give the path of a .deb or .rpm. If it is one, the file is damaged.");
            return false;
        }
        return true;
    }

private:
    // ------------------------------------------------------------------ the archive with the files

    /// Takes `size` bytes from what the files may take.
    void charge(uint64_t size) {
        if (left < size) throw std::runtime_error("its files would take more than " + std::to_string(budget >> 20) + " MB, far more than the package itself");
        left -= size;
    }

    /// Checks an entry and adds it. `path` is as in the archive: "./opt/example".
    void begin(const std::string& path, char kind, uint32_t mode, uint64_t size, const std::string& link) {
        if (rep.otherTool.empty() && !startsWith(path, "./")) throw NotOfKompou{"the form of the paths"};
        Entry e;
        e.path = installedPath(path);
        if (!isInstallPath(e.path)) throw std::runtime_error("a bad path: " + path);
        if (e.path.size() > kMaxPath || link.size() > kMaxPath) throw std::runtime_error("a path that is too long: " + path);
        if (auto [it, added] = seen.emplace(e.path, entries.size()); !added) {
            // Of a folder, the first one counts.
            if (kind != 'd' || entries[it->second].kind != 'd') throw std::runtime_error("an item that is there twice: " + path);
            if (rep.otherTool.empty()) throw NotOfKompou{"the folders"};
            e.leftOut = true;
        }
        e.kind = kind;
        e.mode = mode;
        e.size = size;
        e.link = link;
        pathBytes += path.size() + link.size();
        if (entries.size() >= kMaxItems || pathBytes > kMaxPathBytes) throw std::runtime_error("the package has too many files");
        charge(kItemCost);
        charge(size);
        entries.push_back(std::move(e));
    }

    void data(const char* p, size_t n) {
        auto& e = entries.back();
        if (e.kind == 'l') e.link.append(p, n);
        if (e.kind != 'f') return;
        if (e.start.size() < 64) e.start.append(p, std::min(n, 64 - e.start.size()));
        if (parentOf(merged(e.path)) != kSystemUnitFolder) return;
        if (n > kMaxUnit - e.text.size()) throw std::runtime_error("the unit file " + e.path + " is larger than 1 MB");
        e.text.append(p, n);
    }

    /// The permissions that an entry gets without linux.modes.
    static uint32_t usualMode(const Entry& e) { return e.kind == 'd' ? 0755 : e.kind == 'l' ? 0777 : filePermissions(e.start); }

    static std::string octal(uint32_t m) { return {char('0' + (m >> 9 & 7)), char('0' + (m >> 6 & 7)), char('0' + (m >> 3 & 7)), char('0' + (m & 7))}; }

    /// The items of the product from the entries, as linuxpkg::lower makes them: with every folder above, and what is below /etc
    /// as configuration files. `config`: the configuration files of the package.
    void items(const std::set<std::string>& config) {
        std::map<std::string, Item> all;
        for (auto& e : entries) {
            Item item;
            item.path = e.path;
            item.directory = e.kind == 'd';
            item.link = e.link;
            item.size = e.kind == 'f' ? e.size : 0;
            item.mode = e.mode;
            item.config = e.kind == 'f' && (startsWith(e.path, "/etc/") || config.count(e.path));
            if (const auto mode = usualMode(e); mode != e.mode) {
                if (e.kind == 'l' || isSystemFolder(e.path, rep.rpm ? "rpm" : "deb")) throw NotOfKompou{"the permissions of " + e.path};
                modes[e.path] = octal(e.mode);
            }
            if (item.config && !startsWith(e.path, "/etc/")) configFiles.push_back(e.path);
            all[e.path] = std::move(item);
            for (auto above = parentOf(e.path); !above.empty(); above = parentOf(above)) {
                if (auto it = seen.find(above); it != seen.end() && entries[it->second].kind != 'd') throw std::runtime_error("an item below a file or link: " + e.path);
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
        if (!isPackageName(product.name) || !isVersion(product.version) || product.epoch < 0 || product.epoch > kMaxEpoch || !isMaintainer(product.maintainer) ||
            (!product.revision.empty() && !isRevision(product.revision, rep.rpm ? "rpm" : "deb")))
            throw NotOfKompou{"the name, version or maintainer"};
        const auto expected = rep.rpm ? rpmItems(product) : product.items;
        if (!std::equal(expected.begin(), expected.end(), entries.begin(), entries.end(), [](auto& a, auto& b) { return a.path == b.path; }))
            throw NotOfKompou{"the folders, or the order of the files"};
    }

    /// The archives of Kompou are compressed with gzip, and a rebuild gives those bytes.
    static void requireGzip(Compression c) {
        if (c != Compression::Gzip) throw NotOfKompou{std::string("compressed with ") + compressionName(c)};  // "with nothing" too
    }

    /// Says so when the package has the contents that a rebuild gives, and other bytes: another tool can compress the files again, or
    /// change what stands before them. They are the `size` bytes at `offset`; `start` gets how many they are decompressed, and returns
    /// what Kompou writes before them, or "" not to compare that.
    void checkStored(uint64_t offset, uint64_t size, const std::function<std::string(uint64_t)>& start) {
        sign::Sha256 found, again;
        uint64_t unpacked = 0;
        GzipWriter gz([&](const char* p, size_t n) { again.update(p, n); });
        unpack(opt.packagePath, offset, size, "the files", &found, [&](const char* p, size_t n) {
            unpacked += n;
            gz.write(p, n);
        });
        gz.finish();
        const auto expected = start(unpacked);
        std::string before;
        if (expected.size() == offset) copyFile(opt.packagePath, offset, [&](const char* p, size_t n) { before.append(p, n); });
        if (found.hex() == again.hex() && (expected.empty() || before == expected)) return;
        note("how the package is stored, such as its compression: a rebuilt one has the same contents, and other bytes");
    }

    /// The parts of a .deb that dpkg does not read.
    void otherParts(const DebFile& deb) {
        if (!deb.others.empty()) note("left out: parts of the file that dpkg does not read, such as a signature: " + shortList(deb.others));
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
        requireGzip(deb.control.compression);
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
        requireGzip(compression);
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
        setFullVersion(p, fields["Version"]);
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
        otherParts(deb);
        checkStored(deb.data.offset, deb.data.size, [&](uint64_t) { return debStart(deb.controlTar, deb.data.size, deb.time); });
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
        if (const auto compressor = text(kPayloadCompressor); !compressor.empty() && compressor != "gzip") throw NotOfKompou{"compressed with " + plainText(compressor)};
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
        checkRpmPayload(h, digests);
        if (!same) throw NotOfKompou{"the owners, times or links of the files"};
        payload.digest = digests.compressed;
        payload.archiveDigest = digests.archive;

        auto& p = product;
        p.name = text(kName);
        p.version = text(kVersion);
        const auto epoch = h.numbers(kEpoch);
        p.epoch = epoch.empty() ? 0 : int64_t(epoch[0]);
        if (const auto release = text(kRelease); release != "1") p.revision = release;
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
        payload.size = fs::file_size(fs::u8path(opt.packagePath)) - rpm.payload;
        if (manufacturer.empty() || rpmHeader(p, rpmItems(p), payload, rep.time) != rpm.header) throw NotOfKompou{"the header"};
        note("product.name and product.upgradeCode are not in an .rpm: the definition has made-up values");
        if (rpm.isSigned()) note("the package was signed: build with --signing to sign the rebuilt one (docs/linux.md#signing)");
        checkStored(rpm.payload, payload.size, [&](uint64_t unpacked) {
            payload.archiveSize = unpacked;
            return rpm.isSigned() ? std::string() : rpmStart(p, rpm.header, payload) + rpm.header;
        });
    }

    // ------------------------------------------------------------------ packages of other tools

    void readOtherPackage() {
        if (rep.rpm) readOtherRpm();
        else readOtherDeb();
        product = other.product;
        manufacturer = other.manufacturer;
        places();
        otherLinks();
        otherFiles();
    }

    void readOtherDeb() {
        const auto deb = readDeb(opt.packagePath);
        rep.time = deb.time;
        other = describeDeb(deb);
        otherParts(deb);
        bool top = false;
        readDebData(
            opt.packagePath, deb,
            [&](const TarEntry& e) {
                using Kind = TarEntry::Kind;
                top = installedPath(e.path) == "/";
                if (top) return;
                const bool hard = e.kind == Kind::HardLink;
                size_t data = 0;
                if (hard) {
                    auto it = seen.find(installedPath(e.target));
                    if (it == seen.end() || !entries[it->second].isFile()) throw std::runtime_error("a hard link to nothing: " + e.path + " -> " + e.target);
                    data = entries[it->second].kind == 'h' ? entries[it->second].data : it->second;
                }
                begin(e.path, e.kind == Kind::Directory ? 'd' : e.kind == Kind::Link ? 'l' : hard ? 'h' : e.kind == Kind::File ? 'f' : 's', e.mode,
                      hard ? entries[data].size : e.size, hard ? std::string() : e.target);
                auto& added = entries.back();
                added.data = data;
                if (const auto owner = ownerOf(e); owner != "root:root") added.owner = owner;
            },
            [&](const char* p, size_t n) {
                if (!top) data(p, n);
            },
            [] {});
        copyStarts();
    }

    void readOtherRpm() {
        const auto rpm = readRpm(opt.packagePath);
        const auto header = RpmHeader::parse(rpm.header, kHeaderRegion);
        if (!header) throw std::runtime_error("its header is damaged");
        if (const auto built = header->numbers(rpmtag::kBuildTime); !built.empty()) rep.time = int64_t(built[0]);
        other = describeRpm(*header);
        bool top = false;
        std::map<std::pair<uint64_t, uint64_t>, std::vector<size_t>> hard;  // the names of each file that has several
        const auto digests = readRpmPayload(
            opt.packagePath, rpm,
            [&](const CpioEntry& e) {
                top = installedPath(e.path) == "/";
                if (top) return;
                if (e.isFile() && e.nlink > 1) hard[{e.dev, e.ino}].push_back(entries.size());
                begin(e.path, e.isDirectory() ? 'd' : e.isLink() ? 'l' : e.isFile() ? 'f' : 's', e.mode & 07777, e.size, "");
            },
            [&](const char* p, size_t n) {
                if (!top) data(p, n);
            },
            [] {});
        checkRpmPayload(*header, digests);
        // The data comes with the last name.
        for (auto& [file, names] : hard) {
            auto with = std::find_if(names.rbegin(), names.rend(), [&](size_t i) { return entries[i].size != 0; });
            if (with == names.rend()) continue;
            for (auto i : names) {
                if (entries[i].size) continue;
                entries[i].kind = 'h';
                entries[i].data = *with;
                entries[i].size = entries[*with].size;
                charge(entries[i].size);
            }
        }
        copyStarts();
        for (auto& e : entries) {
            auto it = other.files.find(e.path);
            // rpm installs what the header says: the archive must not show another kind, target or size than that, and has no say in the rest.
            auto same = [&](const OtherPackage::File& f) {
                const char kind = kindOf(f.mode);
                if (e.isFile()) return kind == 'f' && f.size == e.size;
                return e.kind == 'l' ? kind == 'l' && f.link == e.link : e.kind == 'd' ? kind == 'd' : kind != 'f' && kind != 'd' && kind != 'l';
            };
            if (it == other.files.end() || !same(it->second))
                throw std::runtime_error("its files are not those of its header: " + e.path);
            e.mode = it->second.mode & 07777;
            e.owner = it->second.owner;
        }
        for (auto& [path, file] : other.files)
            if (!seen.count(path)) leaveOut(path + (file.flags & rpmtag::kGhost ? " (%ghost)" : " (not in the package)"));
        if (rpm.isSigned()) note("the package was signed: build with --signing to sign the rebuilt one (docs/linux.md#signing)");
    }

    /// Gives the other names of a file what its data showed.
    void copyStarts() {
        for (auto& e : entries)
            if (e.kind == 'h') e.start = entries[e.data].start, e.text = parentOf(merged(e.path)) == kSystemUnitFolder ? entries[e.data].text : std::string();
    }

    void leaveOut(const std::string& what) {
        if (itemsLeftOut.size() < 5) itemsLeftOut.push_back(what);
        ++itemsLeftOutCount;
    }

    /// Whether a definition can have a file in `folder`: it is one of linuxpkg/Folders.h, or below one.
    bool isInFolder(const std::string& folder) const {
        const std::string target = rep.rpm ? "rpm" : "deb";
        return std::any_of(linuxFolders().begin(), linuxFolders().end(), [&](auto& f) {
            const auto path = folderPath(f, target, product.platform);
            return folder == path || startsWith(folder, path + "/");
        });
    }

    /// Finds where the definition has each entry, and leaves out what it cannot have. Links are for otherLinks().
    void places() {
        std::map<std::string, size_t> taken;
        std::set<std::string> parents;
        size_t moved = 0;
        for (auto& e : entries) parents.insert(parentOf(e.path));
        for (size_t i = 0; i < entries.size(); ++i) {
            auto& e = entries[i];
            if (e.leftOut) continue;  // a folder that is there twice
            for (auto above = parentOf(e.path); !above.empty(); above = parentOf(above))
                if (auto it = seen.find(above); it != seen.end()) {
                    if (entries[it->second].kind != 'd') throw std::runtime_error("an item below a file or link: " + e.path);
                    break;  // what is above it was checked with it, or is with a later entry
                }
            if (auto place = merged(e.path); place != e.path) e.moved = std::move(place);
            const auto& place = e.place();
            if (e.kind == 's' || !isUtf8(place)) {
                e.leftOut = true;
                leaveOut(plainText(e.path) + (e.kind == 's' ? " (a device or pipe)" : " (its name is not UTF-8)"));
                continue;
            }
            // The link of a package that keeps /bin and /usr/bin the same: "/bin/example" -> "/usr/bin/example".
            if (const auto to = targetOf(e.path, e.link); e.kind == 'l' && to != e.path && merged(to) == place) {
                e.leftOut = true;
                continue;
            }
            if (e.kind != 'l' && !isInFolder(e.kind == 'd' ? place : parentOf(place))) {
                e.leftOut = true;
                if (e.kind == 'd' && parents.count(e.path)) continue;  // what is in it tells more
                if (e.kind == 'd' && std::any_of(linuxFolders().begin(), linuxFolders().end(), [&](auto& f) { return startsWith(f.path, place + "/"); })) continue;
                const auto slash = place.find('/', startsWith(place, "/usr/") ? 5 : startsWith(place, "/var/") ? 5 : 1);
                ++outside[place.substr(0, slash)];
                continue;
            }
            if (auto [it, added] = taken.emplace(place, i); !added) {
                e.leftOut = true;
                if (e.kind != 'd' || entries[it->second].kind != 'd') leaveOut(e.path + " (it is also at " + place + ")");
                continue;
            }
            if (!e.moved.empty() && e.kind != 'd') ++moved;
        }
        if (moved) note(std::to_string(moved) + (moved == 1 ? " item" : " items") + " of /bin and /lib are in /usr/bin and /usr/lib, which are the same folders on the supported systems");
    }

    /// Keeps the links that lead to something that the definition installs, in the form that it can have.
    void otherLinks() {
        const std::string none;
        std::map<std::string, const std::string*> known;  // the target of a link, "" for the others
        for (auto& e : entries)
            if (!e.leftOut) known[e.place()] = e.kind == 'l' ? &e.link : &none;
        // The folders above them. One that is there for links alone, such as /usr/games, is on the way to those, but it goes with them.
        std::set<std::string> ofLinks;
        for (const bool link : {false, true})
            for (auto& e : entries) {
                if (e.leftOut || link != (e.kind == 'l' && !isInFolder(parentOf(e.place())))) continue;
                for (auto above = parentOf(e.place()); !above.empty(); above = parentOf(above)) {
                    if (!known.emplace(above, &none).second) break;
                    if (link) ofLinks.insert(above);
                }
            }
        uint64_t steps = 0;
        auto linkAt = [&](const std::string& path) {
            auto it = known.find(merged(path));
            const std::string* link = it == known.end() ? nullptr : it->second;
            if ((steps += path.size() + (link ? link->size() : 0)) > kMaxLinkSteps) throw std::runtime_error("the package has too many links");
            return link;
        };
        std::vector<std::pair<Entry*, std::string>> changed;  // later: the old targets are still followed
        for (auto& e : entries) {
            if (e.leftOut || e.kind != 'l') continue;
            // As the system follows it: ".." after a link to a folder is what is above that folder. What the package does not have on the
            // way, such as /usr/bin, is a folder.
            std::string end;
            if (isUtf8(e.link))
                end = merged(followInPackage(e.path, e.link, [&](const std::string& path) {
                    const auto* link = linkAt(path);
                    return link ? link : &none;
                }));
            if (end.empty() || !known.count(end) || ofLinks.count(end)) {
                e.leftOut = true;
                // rpmbuild makes a link there for each program, which leads to it for a debugger.
                if (const std::string ids = "/usr/lib/.build-id"; startsWith(e.path, ids + "/")) ++outside[ids];
                else leaveOut(e.path + " (a link to " + e.link + ")");
                continue;
            }
            // The target in one path: as the link has it when that leads to the same place, maybe through other links, else the place.
            auto to = merged(targetOf(e.path, e.link));
            if (!isInstallPath(to) || followInPackage(e.place(), to, linkAt) != end) to = end;
            const bool stays = !startsWith(e.link, "/") && isInFolder(parentOf(e.place())) && linkStaysBelow(e.place(), e.link) && targetOf(e.place(), e.link) == to;
            if (!stays && e.link != to) changed.emplace_back(&e, to);
        }
        std::vector<std::string> shown;
        for (auto& [e, to] : changed) {
            if (shown.size() < 5) shown.push_back(e->path + " -> " + to);
            e->link = to;
        }
        if (!changed.empty()) note("links that have another, absolute target in linux.links: " + shortList(shown, changed.size()));
    }

    /// What Kompou does with the files in its own way: their modes and owners, configuration files, units.
    void otherFiles() {
        std::vector<std::string> system, managed, kept, replaced;
        size_t systemCount = 0, copies = 0;
        auto add = [](std::vector<std::string>& list, const std::string& what) {
            if (list.size() < 5) list.push_back(what);
        };
        std::set<std::string> found;
        size_t files = 0, keptCount = 0, replacedCount = 0;
        for (auto& e : entries) {
            files += e.kind != 'd';
            if (e.isFile()) found.insert(e.path);
            if (e.leftOut || e.kind == 'l') continue;
            const auto it = other.files.find(e.path);
            const auto capabilities = it == other.files.end() ? std::string() : it->second.capabilities;
            // A program that runs as its owner or group must not run as root because the definition has no owners.
            uint32_t mode = e.mode;
            if (!e.owner.empty() && !startsWith(e.owner, "root:")) mode &= ~04000u;
            if (!e.owner.empty() && !endsWith(e.owner, ":root")) mode &= ~02000u;
            if (e.kind == 'd' && isSystemFolder(e.place(), rep.rpm ? "rpm" : "deb")) {
                if (mode != usualMode(e)) add(system, e.path + " " + octal(e.mode)), ++systemCount;
                mode = usualMode(e);
            } else if (mode != usualMode(e)) {
                modes[e.place()] = octal(mode);
            }
            if (!e.owner.empty() || !capabilities.empty()) {
                add(owners, e.path + " " + octal(e.mode) + " " + (e.owner.empty() ? "root:root" : e.owner) + (capabilities.empty() ? "" : " " + capabilities) + " -> " + octal(mode) + " root:root");
                ++ownersCount;
            }
            if (!e.isFile()) continue;
            copies += e.kind == 'h';
            const bool config = other.config.count(e.path) != 0, etc = startsWith(e.place(), "/etc/");
            if (config && !etc) configFiles.push_back(e.place());
            if (!config && etc) add(kept, e.path), ++keptCount;
            if (config && it != other.files.end() && !(it->second.flags & rpmtag::kNoReplace)) add(replaced, e.path), ++replacedCount;
            if (parentOf(e.place()) == kSystemUnitFolder && isManagedUnit(nameOf(e.place()), e.text)) managed.push_back(nameOf(e.place()));
        }
        if (files && std::all_of(entries.begin(), entries.end(), [](auto& e) { return e.leftOut || e.kind == 'd'; })) {
            const auto what = leftOutItems();
            diags.error("KOMPOU8005", opt.packagePath, "the package installs no files that a definition can have: it has " + what,
                        "A definition installs into the folders of docs/linux.md#folders.");
            throw OutputFolder::Refused();
        }
        for (auto& path : other.config)
            if (!found.count(path) && !other.files.count(path)) other.notes.push_back("left out: the configuration file " + plainText(path) + ", which is not in the package");
        if (copies) note(std::to_string(copies) + (copies == 1 ? " file is" : " files are") + " another name of a file in the package (a hard link): the definition installs copies");
        if (systemCount) note("folders of the system, whose permissions a definition does not set: " + shortList(system, systemCount));
        if (keptCount) note("files below /etc that become configuration files, whose changes an upgrade keeps: " + shortList(kept, keptCount));
        if (replacedCount) note("configuration files that an upgrade no longer replaces: " + shortList(replaced, replacedCount));
        if (!managed.empty()) note("the scripts of Kompou enable and start the units " + shortList(managed));
    }

    std::string leftOutItems() const {
        std::vector<std::string> list;
        for (auto& [folder, count] : outside) list.push_back(plainText(folder) + " (" + std::to_string(count) + (count == 1 ? " item)" : " items)"));
        auto out = list.empty() ? std::string() : shortList(list);
        if (itemsLeftOutCount) out += (out.empty() ? "" : "; ") + shortList(itemsLeftOut, itemsLeftOutCount);
        return out;
    }

    /// What the definition is without, when it is known that there will be one.
    void warnings() {
        const std::string docs = "(docs/linux.md#importing-a-package-of-another-tool).";
        if (!other.changed.empty()) {
            const auto all = join(other.changed, "; ");
            diags.warning("KOMPOU8014", opt.packagePath, "the definition cannot keep the identity of the package: " + all,
                          "apt and dnf take a package with another name for another product, and compare the version that the definition has with\n"
                          "that of the original " + docs);
            note("changed: " + all);
        }
        if (!other.sameVersion.empty())
            note("the version is that of the original, " + other.sameVersion + ": raise linux.revision before you ship the package, because apt and dnf take two packages with one version for the same");
        size_t count = itemsLeftOutCount;
        for (auto& [folder, items] : outside) count += items;
        if (count) {
            const auto all = leftOutItems();
            diags.warning("KOMPOU8012", opt.packagePath, "the definition is without " + std::to_string(count) + (count == 1 ? " item" : " items") + " of the package: " + all,
                          "Kompou installs into the folders of docs/linux.md#folders, and no special files or links to something that is not in the\n"
                          "same package. linux.postinstall can make them, and linux.postremove remove them.");
            note("left out: " + all);
        }
        if (!other.scripts.empty()) {
            std::vector<std::string> names;
            for (auto& s : other.scripts) {
                const bool shell = s.program.empty() || s.program == "/bin/sh" || s.program == "/usr/bin/sh";
                names.push_back(s.name + (s.text.empty() ? " (runs " + s.program + ")" : shell ? "" : " (for " + s.program + ")"));
                if (!s.text.empty()) output.add("linux/scripts/" + s.name, s.text, true);
            }
            const auto all = shortList(names) + (std::any_of(other.scripts.begin(), other.scripts.end(), [](auto& s) { return !s.text.empty(); }) ? ", in linux/scripts/" : "");
            diags.warning("KOMPOU8011", opt.packagePath, "the definition does not run the scripts of the package: " + all,
                          "Read them. The scripts of a definition run at other moments and with other arguments than those of dpkg and rpm: write\n"
                          "them with what is still needed, and give them as linux.preinstall, postinstall, preremove and postremove\n" + docs);
            note("left out: the scripts " + all);
        }
        if (!other.leftOut.empty()) {
            const auto all = shortList(other.leftOut);
            diags.warning("KOMPOU8015", opt.packagePath, "the definition is without properties of the package that it has no key for: " + all,
                          "Look whether another package or an upgrade needs them " + docs);
            constexpr size_t kMost = 100;  // some packages provide thousands of names
            for (size_t i = 0; i < std::min(other.leftOut.size(), kMost); ++i) note("left out: " + plainText(other.leftOut[i]));
            if (other.leftOut.size() > kMost) note("left out: " + std::to_string(other.leftOut.size() - kMost) + " more of these properties");
        }
        if (ownersCount)
            diags.warning("KOMPOU8016", opt.packagePath, "the definition is without the owners or capabilities of files: " + shortList(owners, ownersCount),
                          "Kompou installs everything as root:root, so a service that runs as another user can lack what it has to read or write. Set\n"
                          "what the product needs with chown and setcap in linux.postinstall (docs/linux.md#importing-a-package-of-another-tool).");
        if (ownersCount) note("left out: owners and capabilities: " + shortList(owners, ownersCount));
        for (auto& n : other.notes) note(n);
        note("product.name and product.upgradeCode are not in " + std::string(rep.rpm ? "an .rpm" : "a .deb, nor is product.manufacturer") + ": the definition has made-up values");
    }

    // ------------------------------------------------------------------ the definition

    /// The id of the directory at `path`, made with the folders above it when needed.
    std::string directoryOf(const std::string& path) {
        if (auto it = directoryIds.find(path); it != directoryIds.end()) return it->second;
        const std::string target = rep.rpm ? "rpm" : "deb";
        for (auto& f : linuxFolders())
            if (folderPath(f, target, product.platform) == path) return directoryIds[path] = f.id;
        if (path.empty()) {
            const std::string what = "a file that is below no folder of a definition";
            if (rep.otherTool.empty()) throw NotOfKompou{what};
            throw std::runtime_error(what);  // places() left such files out
        }
        const auto parent = directoryOf(parentOf(path));
        const auto base = toMsiIdentifier(nameOf(path)).substr(0, 60);
        auto id = base;
        // Not the name of a folder of any system: the definition would mean that one.
        auto standard = [](const std::string& s) { return findLinuxFolder(s) || pkg::findMacFolder(s) || msi::isStandardDirectory(s); };
        while (standard(id) || !usedIds.insert(id).second) id = base + "_" + std::to_string(++lastNumber[base] + 1);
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
        for (auto& e : entries)
            if (!e.leftOut) parents.insert(parentOf(e.place()));
        std::map<std::string, std::vector<std::string>> byFolder;
        std::map<std::string, std::string> links;
        for (auto& e : entries) {
            if (e.leftOut) continue;
            const auto& path = e.place();
            if (e.kind == 'd') {
                if (!parents.count(path)) byFolder[path];  // the others are made for what is in them
                continue;
            }
            if (isPlainLink(e)) {
                links[path] = e.link;
                ++rep.links;
                continue;
            }
            if (e.kind == 'l' && !linkStaysBelow(path, e.link)) throw std::runtime_error("a symbolic link that leads out of the package: " + path + " -> " + e.link);
            output.checkPath("files" + path, e.kind == 'l');
            byFolder[parentOf(path)].push_back(path);
            ++(e.kind == 'l' ? rep.links : rep.files);
        }
        Js components = Js::object(true);
        for (auto& [folder, files] : byFolder) {
            const auto id = directoryOf(folder);
            Js c = Js::object();
            c.set("directory", Js::text(id));
            c.set("feature", Js::text("Main"));
            if (!files.empty()) {
                std::sort(files.begin(), files.end());  // other tools have them in any order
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
        if (p.epoch) linux_.set("epoch", Js::number(p.epoch));
        set("revision", p.revision);
        set("maintainer", p.maintainer);
        set("summary", p.summary);
        set("description", p.description);
        set("homepage", p.homepage);
        if (!links.empty()) {
            Js list = Js::object();
            for (auto& [path, to] : links) list.set(path, Js::text(to));
            linux_.set("links", list);
        }
        std::sort(configFiles.begin(), configFiles.end());
        if (!configFiles.empty()) linux_.set("configFiles", listOf(configFiles));
        if (!modes.empty()) {
            Js list = Js::object(modes.size() > 1);
            for (auto& [path, mode] : modes) list.set(path, Js::text(mode));
            linux_.set("modes", list);
        }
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
        std::map<size_t, std::vector<const Entry*>> names;  // the names in the definition of each entry with data
        for (size_t i = 0; i < entries.size(); ++i) {
            auto& e = entries[i];
            if (e.leftOut || e.kind == 'd' || isPlainLink(e)) continue;
            paths.push_back({"files" + e.place(), e.kind == 'l'});
            if (e.kind == 'l') links.emplace_back(paths.back().path, e.link);
            else names[e.kind == 'h' ? e.data : i].push_back(&e);
        }
        output.prepare(paths);
        size_t next = 0;
        const std::vector<const Entry*>* now = nullptr;  // the names of the file that is read
        std::ofstream file;
        auto start = [&](const std::string& path, bool isFile, uint64_t size) {
            const Entry* e = next < entries.size() ? &entries[next] : nullptr;
            // An .rpm has another name of a file as an empty file.
            if (!e || installedPath(path) != e->path || (isFile && (e->kind == 'h' ? size != 0 : e->kind != 'f' || size != e->size)) || (!isFile && e->kind == 'f'))
                throw std::runtime_error("it changed while it was read");  // what was checked is another package
            auto it = names.find(next++);
            now = it == names.end() ? nullptr : &it->second;
            if (now) file = output.create("files" + now->front()->place());
        };
        auto write = [&](const char* p, size_t n) {
            if (now && !file.write(p, std::streamsize(n))) output.cannotWrite("files" + now->front()->place());
        };
        auto end = [&] {
            if (!now) return;
            const auto first = "files" + now->front()->place();
            output.close(file, first, now->front()->mode & 0111);
            for (size_t i = 1; i < now->size(); ++i) {
                const auto path = "files" + (*now)[i]->place();
                auto copy = output.create(path);
                std::ifstream in(output.definition().parent_path() / fs::u8path(first), std::ios::binary);
                if ((*now)[i]->size && !(copy << in.rdbuf())) output.cannotWrite(path);
                output.close(copy, path, (*now)[i]->mode & 0111);
            }
        };
        if (rep.rpm) {
            readRpmPayload(opt.packagePath, readRpm(opt.packagePath), [&](const CpioEntry& e) {
                if (installedPath(e.path) != "/") start(e.path, e.isFile(), e.size);
            }, write, end);
        } else {
            readDebData(
                opt.packagePath, readDeb(opt.packagePath),
                [&](const TarEntry& e) {
                    if (installedPath(e.path) != "/") start(e.path, e.kind == TarEntry::Kind::File, e.size);
                },
                write, end);
        }
        output.makeLinks(links);
    }

    void writeDefinition() {
        const std::string target = rep.rpm ? "rpm" : "deb";
        std::string text = "// Imported from " + commentText(fs::u8path(opt.packagePath).filename().u8string()) + " by `kompou import` (Kompou " + KOMPOU_VERSION + ").\n//\n" +
                           (rep.otherTool.empty() ? "// Built again with the time of the original in the environment (SOURCE_DATE_EPOCH=" + std::to_string(rep.time) + "),\n" +
                                                        "// it gives the same bytes, but for what is listed below:\n"
                                                  : "// Another tool built the package (" + commentText(rep.otherTool) + "). Built again, the definition installs\n" +
                                                        "// the same files under the same package name, but for what is listed below; the bytes are others:\n") +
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
    std::map<std::string, size_t> seen;  // the entry of each path
    size_t pathBytes = 0;
    Product product;
    std::string manufacturer;
    std::vector<std::string> configFiles;  // those that are not below /etc

    // Of a package of another tool:
    OtherPackage other;
    std::vector<std::string> itemsLeftOut;
    size_t itemsLeftOutCount = 0;
    std::map<std::string, std::string> modes;  // linux.modes
    std::vector<std::string> owners;           // files with owners or capabilities, which a definition does not have
    size_t ownersCount = 0;
    std::map<std::string, size_t> outside;  // a folder that no definition can have -> how many items are below it

    std::map<std::string, std::string> directoryIds;  // path -> id
    std::set<std::string> usedIds;
    std::map<std::string, size_t> lastNumber;  // the start of an id -> the last number added to it
    Js directories = Js::object(true), root = Js::object(true);
};

} // namespace

bool importPackage(const ImportOptions& opt, ImportReport& report, Diagnostics& diags) {
    try {
        try {
            return Importer(opt, report, diags, "").run() && !diags.hasErrors();
        } catch (const NotOfKompou& e) {
            return Importer(opt, report, diags, e.what).run() && !diags.hasErrors();
        }
    } catch (const OutputFolder::Refused&) {
        return false;
    } catch (const std::exception& e) {  // the output folder
        diags.error("KOMPOU8004", opt.outPath, e.what(), "Check the output folder.");
        return false;
    }
}

} // namespace kompou::linuxpkg
