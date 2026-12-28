#include "linuxpkg/Rpm.h"

#include "core/Compress.h"
#include "core/Paths.h"
#include "core/Sha1.h"
#include "core/Text.h"
#include "linuxpkg/Folders.h"
#include "linuxpkg/Output.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/RpmTags.h"
#include "linuxpkg/Scripts.h"
#include "sign/Sha256.h"

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <set>
#include <stdexcept>
#include <tuple>

namespace fs = std::filesystem;

namespace kompou::linuxpkg {

using namespace rpmtag;

namespace {

// The tags of the signature.
enum SignatureTag : uint32_t { kHeaderSha1 = 269, kLongPackageSize = 270, kLongPayloadSize = 271, kHeaderSha256 = 273, kPackageSize = 1000, kPayloadSize = 1007 };

constexpr uint32_t kSha256 = 8;  // the number of the algorithm (RFC 9580)

struct Relation {
    std::string name;
    uint32_t flags = 0;
    std::string version;
    bool operator<(const Relation& o) const { return std::tie(name, version, flags) < std::tie(o.name, o.version, o.flags); }
};

Relation relation(const std::string& text) {
    auto r = parseRpmRelation(text).value_or(RpmRelation{text, "", ""});  // linuxpkg::check reported a wrong one
    uint32_t flags = 0;
    for (char c : r.compare) flags |= c == '<' ? kLess : c == '>' ? kGreater : kEqual;
    return {r.name, flags, r.version};
}

void relations(RpmHeader& h, const RelationTags& tags, const std::set<Relation>& list) {
    std::vector<std::string> names, versions;
    std::vector<uint32_t> flags;
    for (auto& r : list) names.push_back(r.name), flags.push_back(r.flags), versions.push_back(r.version);
    h.strings(tags.name, names);
    h.int32(tags.flags, flags);
    h.strings(tags.version, versions);
}

std::set<Relation> relationsOf(const std::vector<std::string>& texts) {
    std::set<Relation> out;
    for (auto& t : texts) out.insert(relation(t));
    return out;
}

std::string releaseOf(const Product& p) { return p.revision.empty() ? "1" : p.revision; }

uint16_t fileMode(const Item& item) { return uint16_t((item.directory ? 0040000 : !item.link.empty() ? 0120000 : 0100000) | item.mode); }
uint64_t fileSize(const Item& item) { return item.directory ? 0 : !item.link.empty() ? item.link.size() : item.size; }

/// A cpio archive in the "newc" format (magic 070701).
class Cpio {
public:
    explicit Cpio(std::function<void(const char*, size_t)> sink) : sink_(std::move(sink)) {}

    void header(const std::string& name, uint32_t inode, uint32_t mode, uint32_t links, uint32_t time, uint64_t size) {
        std::string h = "070701";
        const uint32_t fields[] = {inode, mode, 0, 0, links, time, uint32_t(size), 0, inode ? 1u : 0u, 0, 0, uint32_t(name.size() + 1), 0};
        for (auto v : fields)
            for (int shift = 28; shift >= 0; shift -= 4) h += "0123456789abcdef"[v >> shift & 15];
        h += name + '\0';
        data(h.data(), h.size());
        pad();
    }
    void data(const char* bytes, size_t size) {
        sink_(bytes, size);
        written_ += size;
    }
    void pad() {
        if (written_ % 4) data("\0\0\0", 4 - size_t(written_ % 4));
    }
    uint64_t size() const { return written_; }

private:
    std::function<void(const char*, size_t)> sink_;
    uint64_t written_ = 0;
};

RpmPayload writePayload(const std::vector<Item>& items, const std::string& path, int64_t time) {
    RpmPayload payload;
    std::ofstream out(fs::u8path(path), std::ios::binary | std::ios::trunc);
    sign::Sha256 digest, archiveDigest;
    GzipWriter gz([&](const char* b, size_t n) {
        out.write(b, std::streamsize(n));
        digest.update(b, n);
        payload.size += n;
    });
    Cpio cpio([&](const char* b, size_t n) {
        gz.write(b, n);
        archiveDigest.update(b, n);
    });
    uint32_t inode = 0;  // one for each entry: the same number would make hard links of them
    for (auto& item : items) {
        cpio.header("." + item.path, ++inode, fileMode(item), item.directory ? 2 : 1, uint32_t(time), fileSize(item));
        std::string hex;
        if (!item.link.empty()) cpio.data(item.link.data(), item.link.size());
        else if (!item.directory) {
            sign::Sha256 file;
            copyFile(item.source, item.size, [&](const char* b, size_t n) {
                cpio.data(b, n);
                file.update(b, n);
            });
            hex = file.hex();
        }
        cpio.pad();
        payload.fileDigests.push_back(hex);
    }
    cpio.header("TRAILER!!!", 0, 0, 1, 0, 0);
    gz.finish();
    out.close();
    if (!out) throw std::runtime_error("cannot write " + path);
    payload.archiveSize = cpio.size();
    payload.digest = digest.hex();
    payload.archiveDigest = archiveDigest.hex();
    return payload;
}

void fileTags(RpmHeader& h, const std::vector<Item>& items, const RpmPayload& payload, int64_t time) {
    // The path of a file is a folder ("/opt/example/", sorted) and a name in it.
    std::map<std::string, uint32_t> folders;
    auto folderOf = [](const Item& item) { return item.path.substr(0, item.path.rfind('/') + 1); };
    for (auto& item : items) folders[folderOf(item)] = 0;
    std::vector<std::string> folderNames;
    for (auto& [name, index] : folders) index = uint32_t(folderNames.size()), folderNames.push_back(name);

    std::vector<std::string> names, links;
    std::vector<uint32_t> sizes, flags, inodes, indexes;
    std::vector<uint16_t> modes;
    for (auto& item : items) {
        names.push_back(item.path.substr(item.path.rfind('/') + 1));
        indexes.push_back(folders[folderOf(item)]);
        links.push_back(item.link);
        sizes.push_back(uint32_t(fileSize(item)));
        modes.push_back(fileMode(item));
        // noreplace: an upgrade keeps the changes of the user, and puts the new file next to it (.rpmnew).
        flags.push_back(item.config ? kConfig | kNoReplace : 0);
        inodes.push_back(uint32_t(inodes.size() + 1));
    }
    const size_t n = items.size();
    h.strings(kBaseNames, names);
    h.strings(kDirNames, folderNames);
    h.int32(kDirIndexes, indexes);
    h.int32(kFileSizes, sizes);
    h.int16(kFileModes, modes);
    h.int16(kFileRdevs, std::vector<uint16_t>(n, 0));
    h.int32(kFileMtimes, std::vector<uint32_t>(n, uint32_t(time)));
    h.strings(kFileDigests, payload.fileDigests);
    h.strings(kFileLinkTos, links);
    h.int32(kFileFlags, flags);
    h.strings(kFileUserName, std::vector<std::string>(n, "root"));
    h.strings(kFileGroupName, std::vector<std::string>(n, "root"));
    h.int32(kFileVerifyFlags, std::vector<uint32_t>(n, 0xFFFFFFFF));
    h.int32(kFileDevices, std::vector<uint32_t>(n, 1));
    h.int32(kFileInodes, inodes);
    h.strings(kFileLangs, std::vector<std::string>(n, ""));
    h.int32(kFileDigestAlgo, {kSha256});
}

} // namespace

std::string rpmHeader(const Product& p, const std::vector<Item>& items, const RpmPayload& payload, int64_t time) {
    const std::string release = releaseOf(p), full = (p.epoch ? std::to_string(p.epoch) + ":" : "") + p.version + "-" + release;
    RpmHeader h;
    h.strings(kI18nTable, {"C"});
    h.string(kName, p.name);
    h.string(kVersion, p.version);
    h.string(kRelease, release);
    if (p.epoch) h.int32(kEpoch, {uint32_t(p.epoch)});
    h.text(kSummary, p.summary);
    h.text(kDescription, p.description.empty() ? p.summary : p.description);
    h.int32(kBuildTime, {uint32_t(time)});
    h.string(kBuildHost, "localhost");  // not that of the build machine: the bytes are the same everywhere
    uint64_t size = 0;
    for (auto& item : items) size += item.directory || !item.link.empty() ? 0 : item.size;
    if (size > 0xFFFFFFFF) h.int64(kLongSize, size);
    else h.int32(kSize, {uint32_t(size)});
    if (!p.vendor.empty()) h.string(kVendor, p.vendor);
    h.string(kLicense, p.rpm.license);
    h.string(kPackager, p.maintainer);
    h.text(kGroup, "Unspecified");
    if (!p.homepage.empty()) h.string(kUrl, p.homepage);
    h.string(kOs, "linux");
    h.string(kArch, rpmArchitecture(p.platform));
    h.string(kSourceRpm, p.name + "-" + p.version + "-" + release + ".src.rpm");  // rpm takes a package without it for a source package
    h.string(kEncoding, "utf-8");
    h.string(kPayloadFormat, "cpio");
    h.string(kPayloadCompressor, "gzip");
    h.string(kPayloadFlags, "9");
    h.strings(kPayloadDigest, {payload.digest});
    h.int32(kPayloadDigestAlgo, {kSha256});
    h.strings(kPayloadDigestAlt, {payload.archiveDigest});
    if (!items.empty()) fileTags(h, items, payload, time);

    // The architecture in the name lets a package ask for this one ("example(x86-64)"), as in packages of rpmbuild.
    const std::string isa = p.platform == ir::Platform::X86 ? "x86-32" : p.platform == ir::Platform::Arm64 ? "aarch-64" : "x86-64";
    relations(h, kProvides, {{p.name, kEqual, full}, {p.name + "(" + isa + ")", kEqual, full}});
    const auto conflicts = relationsOf(p.rpm.conflicts), obsoletes = relationsOf(p.rpm.obsoletes), recommends = relationsOf(p.rpm.recommends);
    relations(h, kConflicts, conflicts);
    relations(h, kObsoletes, obsoletes);
    relations(h, kRecommends, recommends);

    const auto requires_ = relationsOf(p.rpm.requires_);
    auto needed = requires_;
    for (auto& library : p.libraries) needed.insert({library, kFoundRequires, ""});
    const auto scripts = rpmScripts(p);
    auto script = [&](const std::string& text, uint32_t tag, uint32_t programTag, uint32_t flag) {
        if (text.empty()) return;
        h.string(tag, text);
        h.string(programTag, "/bin/sh");
        needed.insert({"/bin/sh", kInterpreter | flag, ""});
    };
    script(scripts.pre, kPreIn, kPreInProg, kScriptPreIn);
    script(scripts.post, kPostIn, kPostInProg, kScriptPreIn << 1);
    script(scripts.preun, kPreUn, kPreUnProg, kScriptPreIn << 2);
    script(scripts.postun, kPostUn, kPostUnProg, kScriptPreIn << 3);
    script(scripts.posttrans, kPostTrans, kPostTransProg, kScriptPostTrans);
    // What rpm itself has to understand.
    auto feature = [&](const char* name, const char* since) { needed.insert({std::string("rpmlib(") + name + ")", kRpmlib | kLess | kEqual, since}); };
    bool tilde = full.find('~') != std::string::npos, caret = full.find('^') != std::string::npos, rich = false;
    for (auto* list : {&requires_, &recommends, &conflicts, &obsoletes})
        for (auto& r : *list) {
            rich |= r.name[0] == '(';
            const auto& text = r.name[0] == '(' ? r.name : r.version;
            tilde |= text.find('~') != std::string::npos;
            caret |= text.find('^') != std::string::npos;
        }
    feature("CompressedFileNames", "3.0.4-1");
    feature("FileDigests", "4.6.0-1");
    feature("PayloadFilesHavePrefix", "4.0-1");
    if (tilde) feature("TildeInVersions", "4.10.0-1");
    if (caret) feature("CaretInVersions", "4.15.0-1");
    if (rich) feature("RichDependencies", "4.12.0-1");
    relations(h, kRequires, needed);
    return h.bytes(63);
}

namespace {

std::string lead(const Product& p) {
    std::string out("\xED\xAB\xEE\xDB\x03\x00\x00\x00", 8);  // the magic, version 3.0, a binary package
    out += '\0', out += char(p.platform == ir::Platform::Arm64 ? 19 : 1);
    std::string name = (p.name + "-" + p.version + "-" + releaseOf(p)).substr(0, 65);
    name.resize(66, '\0');
    out += name;
    out += std::string("\x00\x01\x00\x05", 4);  // Linux, and a signature in the structure of a header
    out.resize(96, '\0');
    return out;
}

} // namespace

const char* rpmArchitecture(ir::Platform platform) {
    return platform == ir::Platform::X86 ? "i686" : platform == ir::Platform::Arm64 ? "aarch64" : "x86_64";
}

std::vector<Item> rpmItems(const Product& p) {
    // The folders that other packages have, with owners and modes that can differ between the systems (/usr/bin is 0555 in Fedora):
    // the folders of LinuxFolder with those above them, the sizes and kinds of icons, and others that a link can be in.
    std::set<std::string> shared = {"/usr/lib64/lv2", "/usr/lib64/cmake", "/usr/lib64/pkgconfig", "/usr/include", "/usr/local/bin", "/usr/local/etc", "/usr/local/games",
                                    "/usr/local/include", "/usr/local/libexec", "/usr/local/sbin", "/usr/local/src", "/usr/local/share/applications", "/usr/local/share/info",
                                    "/usr/local/lib", "/usr/local/lib64", "/usr/local/share", "/usr/share/doc", "/usr/share/man", "/usr/share/licenses",
                                    "/usr/share/metainfo", "/usr/share/pixmaps", "/usr/lib/udev", "/usr/lib/udev/rules.d", "/usr/lib/systemd/user",
                                    "/etc/xdg", "/etc/xdg/autostart", "/etc/udev", "/etc/udev/rules.d", "/etc/systemd", "/etc/systemd/system"};
    for (auto& f : linuxFolders())
        for (std::string path = f.path; !path.empty(); path.resize(path.rfind('/'))) shared.insert(path);
    const std::string icons = std::string(findLinuxFolder("LinuxIconsFolder")->path) + "/", manuals = "/usr/share/man/", localManuals = "/usr/local/share/man";
    auto isShared = [&](const std::string& path) {
        return shared.count(path) || (path.rfind(icons, 0) == 0 && std::count(path.begin() + std::ptrdiff_t(icons.size()), path.end(), '/') <= 1) ||
               path.rfind(manuals, 0) == 0 || path == localManuals || path.rfind(localManuals + "/", 0) == 0;
    };
    std::vector<Item> out;
    for (auto& item : p.items)
        if (!item.directory || !isShared(item.path)) out.push_back(item);
    return out;
}

bool buildRpm(const Product& p, const std::string& outPath, int64_t time, Diagnostics& d) {
    return writePackage(outPath, d, [&](std::ostream& out) {
        PrivateFolder work("rpm");
        const auto path = (work.path / "payload").u8string();
        const auto items = rpmItems(p);
        const auto payload = writePayload(items, path, time);
        const auto header = rpmHeader(p, items, payload, time);

        RpmHeader signature;
        signature.string(kHeaderSha1, sha1Hex(header));
        signature.string(kHeaderSha256, sign::sha256Hex(header));
        const uint64_t size = header.size() + payload.size;
        if (size > 0xFFFFFFFF) signature.int64(kLongPackageSize, size);
        else signature.int32(kPackageSize, {uint32_t(size)});
        if (payload.archiveSize > 0xFFFFFFFF) signature.int64(kLongPayloadSize, payload.archiveSize);
        else signature.int32(kPayloadSize, {uint32_t(payload.archiveSize)});
        out << lead(p) << signature.paddedBytes(62) << header;
        copyFile(path, payload.size, [&](const char* b, size_t n) { out.write(b, std::streamsize(n)); });
    });
}

} // namespace kompou::linuxpkg
