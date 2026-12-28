// Unit tests of `kompou import` of .deb and .rpm files (linuxpkg/Import) and its readers (linuxpkg/TarReader, DebReader, RpmReader,
// RpmHeader): what the writers make is read back, and packages that are damaged, made to do harm or built by another tool are
// refused before anything is written. The crafted packages come from the writers of Kompou, which write any path they are given;
// damaged ones come from a fixed sequence of random numbers, so every run tests the same.
//
//   kompou_linux_reader_tests <work dir>
#include "core/Compress.h"
#include "core/Diagnostics.h"
#include "core/Text.h"
#include "linuxpkg/Deb.h"
#include "linuxpkg/DebReader.h"
#include "linuxpkg/Import.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/RpmHeader.h"
#include "linuxpkg/RpmReader.h"
#include "linuxpkg/Tar.h"
#include "linuxpkg/TarReader.h"

#include <algorithm>
#include <cstdint>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <random>
#include <stdexcept>
#include <string>
#include <typeinfo>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace kompou;
using namespace kompou::linuxpkg;

namespace {

int g_failures = 0;
int g_checks = 0;
fs::path g_work;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                  \
    } while (0)

/// `f` must throw std::runtime_error, and no other exception, with `part` in its message.
#define CHECK_REFUSED(part, ...)                                                                                   \
    do {                                                                                                           \
        ++g_checks;                                                                                                \
        std::string why = refusal([&] { __VA_ARGS__; });                                                           \
        if (why.find(part) == std::string::npos) {                                                                 \
            ++g_failures;                                                                                          \
            std::fprintf(stderr, "%s(%d): expected \"%s\", got \"%s\"\n", __FILE__, __LINE__, part, why.c_str()); \
        }                                                                                                          \
    } while (0)

std::string refusal(const std::function<void()>& f) {
    try {
        f();
    } catch (const std::runtime_error& e) {
        return e.what();
    } catch (const std::exception& e) {
        return std::string("<another exception> ") + typeid(e).name();
    }
    return "<not refused>";
}

std::string file(const std::string& name) { return (g_work / fs::u8path(name)).u8string(); }

std::string write(const std::string& name, const std::string& bytes) {
    std::ofstream out(fs::u8path(file(name)), std::ios::binary | std::ios::trunc);
    out.write(bytes.data(), std::streamsize(bytes.size()));
    return file(name);
}

std::string readBytes(const std::string& path) {
    std::ifstream in(fs::u8path(path), std::ios::binary);
    return {std::istreambuf_iterator<char>(in), {}};
}

constexpr int64_t kTime = 1700000000;

// ------------------------------------------------------------------ tar and the header of an .rpm

/// "f ./a 644 data", one line per entry.
std::string listing(const std::string& tar, size_t piece = 4096) {
    std::string out;
    TarReader reader(
        [&](const TarEntry& e) {
            char mode[16];
            std::snprintf(mode, sizeof mode, "%o", unsigned(e.mode));
            out += std::string(1, "fdlhs"[int(e.kind)]) + " " + e.path + " " + mode + (e.target.empty() ? "" : " -> " + e.target) + " ";
        },
        [&](const char* p, size_t n) { out.append(p, n); }, [&] { out += "\n"; });
    for (size_t at = 0; at < tar.size(); at += piece) reader.write(tar.data() + at, std::min(piece, tar.size() - at));
    reader.finish();
    return out;
}

std::string tarOf(const std::function<void(TarWriter&)>& fill) {
    std::string tar;
    TarWriter w([&](const char* p, size_t n) { tar.append(p, n); }, kTime);
    fill(w);
    w.finish();
    return tar;
}

/// A header block with these bytes at these places, and its checksum.
std::string block(std::vector<std::pair<size_t, std::string>> fields) {
    std::string b(512, '\0');
    b.replace(100, 8, std::string("0000644\0", 8));
    for (auto& [at, bytes] : fields) b.replace(at, bytes.size(), bytes);
    b.replace(148, 8, 8, ' ');
    unsigned sum = 0;
    for (char c : b) sum += uint8_t(c);
    char digits[8];
    std::snprintf(digits, sizeof digits, "%06o", sum);
    return b.replace(148, 7, std::string(digits, 7));
}

void testTar() {
    const std::string name = "./" + std::string(150, 'n'), target(120, 't');
    const auto tar = tarOf([&](TarWriter& w) {
        w.directory("./", 0755);
        w.file("./a", 0644, "one");
        w.file("./empty", 0755, "");
        w.link("./l", "a");
        w.file(name, 0644, std::string(512, 'x'));
        w.link(name + "l", target);
        w.directory(name + "d/", 0700);
    });
    const std::string expected = "d ./ 755 \nf ./a 644 one\nf ./empty 755 \nl ./l 777 -> a \nf " + name + " 644 " + std::string(512, 'x') + "\nl " + name + "l 777 -> " +
                                 target + " \nd " + name + "d/ 700 \n";
    for (size_t piece : {size_t(1), size_t(511), size_t(513), tar.size()}) CHECK(listing(tar, piece) == expected);

    // What other tools write: a prefix of ustar, a binary size, a hard link, the old format.
    const std::string zeros(1024, '\0'), ustar("ustar\0" "00", 8);
    CHECK(listing(block({{0, "name"}, {257, ustar}, {345, "some/folder"}, {156, "0"}}) + zeros) == "f some/folder/name 644 \n");
    CHECK(listing(block({{0, "b"}, {124, "\x80" + std::string(10, '\0') + "\x03"}}) + "abc" + std::string(509, '\0') + zeros) == "f b 644 abc\n");
    CHECK(listing(block({{0, "h"}, {156, "1"}, {157, "./a"}}) + zeros) == "h h 644 -> ./a \n");
    CHECK(listing(block({{0, "c"}, {156, "3"}}) + zeros) == "s c 644 \n");
    CHECK(listing(tar + std::string(10240, '\0')) == expected);

    CHECK_REFUSED("ends early", listing(tar.substr(0, tar.size() - 1024)));
    CHECK_REFUSED("ends early", listing(tar.substr(0, 1000)));
    CHECK_REFUSED("ends early", listing(""));
    CHECK_REFUSED("data after the end", listing(tar + "x"));
    CHECK_REFUSED("data after the end", listing(tar + std::string(2 << 20, '\0')));
    CHECK_REFUSED("not a tar archive", listing([&] {
        auto changed = tar;
        changed[0] = '-';
        return changed;
    }()));
    CHECK_REFUSED("a damaged header", listing(std::string(512, 'a')));
    CHECK_REFUSED("of a kind", listing(block({{0, "x"}, {156, "x"}}) + zeros));
    CHECK_REFUSED("without a name", listing(block({}) + zeros));
    CHECK_REFUSED("data of an entry", listing(block({{0, "l"}, {156, "2"}, {124, "00000000001"}}) + zeros));
    CHECK_REFUSED("too large", listing(block({{0, "l"}, {124, std::string(12, '\xFF')}}) + zeros));
    CHECK_REFUSED("a damaged header", listing(block({{0, "l"}, {124, "12x"}}) + zeros));
    const auto longName = block({{0, "././@LongLink"}, {156, "L"}, {124, "00000000003"}});
    auto padded = [](std::string s) { return s + std::string(512 - s.size(), '\0'); };
    CHECK_REFUSED("long name", listing(longName + padded("abc") + zeros));                             // no zero byte at the end
    CHECK_REFUSED("long name", listing(longName + padded("ab") + longName + padded("ab") + zeros));    // two for one entry
    CHECK_REFUSED("long name", listing(longName + padded("ab") + zeros));                              // and none
    CHECK_REFUSED("long name", listing(block({{0, "x"}, {156, "L"}, {124, "00000100000"}}) + zeros));  // too long
}

void testHeader() {
    RpmHeader h;
    h.string(1000, "name");
    h.strings(1001, {"a", "", "c"});
    h.text(1002, "text");
    h.int16(1003, {1, 65535});
    h.int32(1004, {7, 0xFFFFFFFF});
    h.int64(1005, 1ull << 40);
    const auto bytes = h.bytes(kHeaderRegion);
    auto read = RpmHeader::parse(bytes, kHeaderRegion);
    CHECK(read && read->bytes(kHeaderRegion) == bytes);
    CHECK((read->stringValues(1001) == std::vector<std::string>{"a", "", "c"}) && read->stringValues(1002)[0] == "text" && read->stringValues(1000).size() == 1);
    CHECK((read->numbers(1003) == std::vector<uint64_t>{1, 65535}) && (read->numbers(1004) == std::vector<uint64_t>{7, 0xFFFFFFFF}) && read->numbers(1005)[0] == 1ull << 40);
    CHECK(read->numbers(1000).empty() && read->stringValues(1004).empty() && read->numbers(5).empty() && read->stringValues(5).empty());
    // Many entries with the same data: far more memory than the structure has bytes.
    auto number = [](uint32_t v) { return std::string{char(v >> 24), char(v >> 16), char(v >> 8), char(v)}; };
    std::string shared("\x8E\xAD\xE8\x01\0\0\0\0", 8);
    shared += number(100) + number(10000);
    for (uint32_t i = 0; i < 100; ++i) shared += number(2000 + i) + number(7) + number(0) + number(10000);
    shared += std::string(10000, 'x');
    CHECK(!RpmHeader::parse(shared, kHeaderRegion));
}

// ------------------------------------------------------------------ kompou import

struct Imported {
    bool ok = false;
    std::string codes, message, text;  // the errors and warnings; the definition
    ImportReport report;
};

/// Imports into the folder `out` of the work folder, which is emptied first unless `keep`.
Imported import(const std::string& package, const std::string& out, bool keep = false, const std::function<void(ImportOptions&)>& change = {}) {
    std::error_code ec;
    if (!keep) fs::remove_all(g_work / out, ec);
    ImportOptions opt;
    opt.packagePath = package;
    opt.outPath = file(out + "/installer.ts");
    opt.force = keep;
    if (change) change(opt);
    Imported r;
    Diagnostics d;
    r.ok = importPackage(opt, r.report, d);
    for (auto& i : d.items) {
        if (kWindows && i.code == "KOMPOU8009") continue;  // only some users of Windows can make links
        r.codes += i.code + " ";
        r.message += i.message + "\n";
    }
    r.text = readBytes(opt.outPath);
    return r;
}

/// The package is refused with this code before anything is written.
#define CHECK_IMPORT_REFUSED(code, part, ...)                                                                                  \
    do {                                                                                                                       \
        auto r = import(__VA_ARGS__, "refused");                                                                               \
        ++g_checks;                                                                                                            \
        if (r.ok || r.codes != std::string(code) + " " || r.message.find(part) == std::string::npos || fs::exists(g_work / "refused")) { \
            ++g_failures;                                                                                                      \
            std::fprintf(stderr, "%s(%d): expected %s \"%s\", got %s\"%s\"\n", __FILE__, __LINE__, code, part, r.codes.c_str(), r.message.c_str()); \
        }                                                                                                                      \
    } while (0)

struct File {
    std::string path, data;
    char kind = 'f';  // f file, l link (`data` is its target), d folder
    uint32_t mode = 0;
};

/// A product as linuxpkg::lower gives it, with these files and the folders above them.
Product productOf(const std::vector<File>& files) {
    Product p;
    p.name = "unit";
    p.version = "1.0";
    p.vendor = "Unit";
    p.maintainer = "Unit <unit@example.com>";
    p.summary = "A unit test";
    p.rpm.license = "MIT";
    std::map<std::string, Item> items;
    int n = 0;
    for (auto& f : files) {
        Item i;
        i.path = f.path;
        i.directory = f.kind == 'd';
        i.mode = f.mode ? f.mode : f.kind == 'd' ? 0755 : f.kind == 'l' ? 0777 : filePermissions(f.data.substr(0, 64));
        i.config = f.kind == 'f' && startsWith(f.path, "/etc/");
        if (f.kind == 'l') i.link = f.data;
        if (f.kind == 'f') i.source = write("source-" + std::to_string(n++), f.data), i.size = f.data.size();
        items[f.path] = i;
        for (auto above = f.path.substr(0, f.path.rfind('/')); !above.empty() && !items.count(above); above = above.substr(0, above.rfind('/'))) {
            items[above].path = above;
            items[above].directory = true;
            items[above].mode = 0755;
        }
    }
    for (auto& [path, i] : items) p.items.push_back(i);
    return p;
}

std::string build(const Product& p, const std::string& kind) {
    static int n = 0;
    const auto path = file("unit-" + std::to_string(n++) + "." + kind);
    Diagnostics d;
    CHECK((kind == "deb" ? buildDeb : buildRpm)(p, path, kTime, d));
    return path;
}

/// A .deb of these archives, as they are.
std::string debOf(const std::string& control, const std::string& data, const std::string& controlName = "control.tar.gz", const std::string& dataName = "data.tar.gz") {
    std::string out = "!<arch>\n";
    for (auto& [name, bytes] : {std::pair<std::string, std::string>{"debian-binary", "2.0\n"}, {controlName, control}, {dataName, data}}) {
        char h[61];
        std::snprintf(h, sizeof h, "%-16s%-12lld%-6s%-6s%-8s%-10zu`\n", name.c_str(), static_cast<long long>(kTime), "0", "0", "100644", bytes.size());
        out += h + bytes + (bytes.size() % 2 ? "\n" : "");
    }
    return write("crafted.deb", out);
}

const std::string kFolder = "/opt/unit/";

void testImport() {
    for (std::string kind : {"deb", "rpm"}) {
        auto p = productOf({{kFolder + "a.txt", "a"}, {kFolder + "run", "#!/bin/sh\n"}, {kFolder + "near", "a.txt", 'l'}, {"/usr/bin/unit", kFolder + "run", 'l'},
                            {"/etc/unit.conf", "c"}, {kFolder + "empty", "", 'd'}});
        p.libraries = {"libc.so.6()(64bit)", "libc.so.6(GLIBC_2.34)(64bit)"};
        const auto package = build(p, kind);
        auto r = import(package, "plain");
        CHECK(r.ok && r.codes.empty() && r.report.files == 3 && r.report.links == 2 && r.report.time == kTime && r.report.rpm == (kind == "rpm"));
        CHECK(readBytes(file("plain/files/opt/unit/a.txt")) == "a" && r.text.find("links: { \"/usr/bin/unit\": \"/opt/unit/run\" }") != std::string::npos);
        CHECK(r.text.find("packageName: \"unit\"") != std::string::npos && r.text.find("configFiles") == std::string::npos);
        if (!kWindows) CHECK(fs::read_symlink(g_work / "plain/files/opt/unit/near") == "a.txt" && !fs::exists(g_work / "plain/files/usr"));
        // Again into the same folder, over what is there; and not without --force.
        write("plain/files/opt/unit/a.txt", "changed");
        CHECK(import(package, "plain", true).ok && readBytes(file("plain/files/opt/unit/a.txt")) == "a");
        r = import(package, "plain", true, [](auto& o) { o.force = false; });
        CHECK(!r.ok && r.codes == "KOMPOU8002 ");

        // The scripts of the definition, also with what Kompou writes around them.
        const std::string body = "x() (\nset +e\n)\ncase \"$1\" in\nesac\n(\n)\n";
        for (auto& [script, back] : {std::pair<std::string, std::string>{"#!/bin/sh\n" + body, "#!/bin/sh\n" + body}, {"#!/bin/sh -e\nexit 0", "#!/bin/sh\nset -e\nexit 0\n"},
                                     {"#!/bin/sh\n", "#!/bin/sh\n"}, {"#!/bin/sh\n)\n", "#!/bin/sh\n)\n"}, {"#!/bin/sh\n\n\n", "#!/bin/sh\n\n\n"}}) {
            p.preinstall = p.postinstall = p.preremove = p.postremove = script;
            r = import(build(p, kind), "scripts");
            CHECK(r.ok);
            for (auto* name : {"preinstall", "postinstall", "preremove", "postremove"}) CHECK(readBytes(file(std::string("scripts/linux/") + name)) == back);
        }

        // Paths and links that lead elsewhere.
        auto with = [&](const std::vector<File>& files) { return build(productOf(files), kind); };
        for (auto* path : {"/../evil", "/opt/../../evil", "/opt//evil", "/opt/./evil", "/opt/a\nb"}) {
            auto q = productOf({{kFolder + "a", "a"}});
            q.items.back().path = path;
            CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", build(q, kind));
        }
        for (auto* target : {"../../..", "../../../evil", "a/../../../../evil", "/../evil", "/etc/../x"}) CHECK_IMPORT_REFUSED("KOMPOU8001", "leads out of the package", with({{kFolder + "a", target, 'l'}}));
        CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file or link", with({{"/opt/a", "/opt", 'l'}, {"/opt/a/evil", "evil"}}));
        auto twice = productOf({{kFolder + "a", "a"}});
        twice.items.push_back(twice.items.back());
        CHECK_IMPORT_REFUSED("KOMPOU8001", "there twice", build(twice, kind));
        // What Kompou does not write: other permissions, another order, a missing folder, no folder of a definition.
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the permissions of /opt/unit/a", with({{kFolder + "a", "a", 'f', 04755}}));
        auto turned = productOf({{kFolder + "a", "a"}, {kFolder + "b", "b"}});
        std::swap(turned.items[turned.items.size() - 1], turned.items[turned.items.size() - 2]);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the order of the files", build(turned, kind));
        turned = productOf({{kFolder + "a", "a"}});
        turned.items.erase(turned.items.end() - 2);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the folders", build(turned, kind));
        CHECK_IMPORT_REFUSED("KOMPOU8001", "below no folder", with({{"/srv/a", "a"}}));
        auto named = productOf({{kFolder + "a", "a"}});
        named.name = "Unit";
        CHECK_IMPORT_REFUSED("KOMPOU8001", "the name, version or maintainer", build(named, kind));

        // Names that Windows takes as paths or devices are ordinary ones elsewhere.
        for (auto* name : {"..\\..\\evil", "C:evil", "NUL", "con.txt"}) {
            if (kWindows) CHECK_IMPORT_REFUSED("KOMPOU8004", "Windows does not allow", with({{kFolder + name, "evil"}}));
            else CHECK(import(with({{kFolder + name, "evil"}}), "name").ok && readBytes(file(std::string("name/files/opt/unit/") + name)) == "evil");
        }
        // "A" and "a" are one file on most Macs and on Windows, and so are the two ways to write an accent.
        for (auto& [one, other] : {std::pair<std::string, std::string>{"A", "a"}, {"\xC3\xA9", "e\xCC\x81"}})
            for (char what : {'f', 'l'}) {
                r = import(with({{kFolder + "x", "x"}, {kFolder + one, "x", what}, {kFolder + other, "x", what}}), "case");
                const auto there = std::distance(fs::directory_iterator(g_work / "case/files/opt/unit"), {});
                CHECK(r.ok ? there == 3 || kWindows : r.codes == "KOMPOU8004 " && r.message.find("the same file") != std::string::npos);
            }
        // Links that are in the output folder already.
        fs::create_directories(g_work / "outside");
        write("outside/kept.txt", "kept");
        std::error_code ec;
        for (auto* where : {"files", "files/opt", "files/opt/unit/a.txt", "installer.ts"}) {
            fs::remove_all(g_work / "linked", ec);
            fs::create_directories((g_work / "linked" / where).parent_path());
            if (std::string(where).find('.') == std::string::npos) fs::create_directory_symlink(g_work / "outside", g_work / "linked" / where, ec);
            else fs::create_symlink(g_work / "outside/kept.txt", g_work / "linked" / where, ec);
            if (ec) break;  // Windows without the right to make them
            r = import(package, "linked", true);
            CHECK(!r.ok && r.codes == "KOMPOU8004 ");
            CHECK(readBytes(file("outside/kept.txt")) == "kept" && std::distance(fs::directory_iterator(g_work / "outside"), {}) == 1);
        }
        // Far more data than the package has.
        const auto large = with({{kFolder + "zeros", std::string(3 << 20, '\0')}});
        auto limit = [](uint64_t bytes) { return [bytes](ImportOptions& o) { o.maxFiles = bytes, o.maxGrowth = 1; }; };
        r = import(large, "large", false, limit(2 << 20));
        CHECK(!r.ok && r.codes == "KOMPOU8001 " && r.message.find("far more than the package") != std::string::npos && !fs::exists(g_work / "large"));
        CHECK(import(large, "large", false, limit(4 << 20)).ok);
        CHECK_IMPORT_REFUSED("KOMPOU8001", "cannot read", write("short." + kind, readBytes(package).substr(0, readBytes(package).size() / 2)));
    }
}

void testOtherTools() {
    // A .deb that dpkg-deb or another tool wrote.
    const auto p = productOf({{kFolder + "a", "a"}});
    const auto control = debControlTar(p, kTime);
    auto data = [&](uint32_t mode = 0644) {
        return tarOf([&](TarWriter& w) {
            w.directory("./", 0755);
            w.directory("./opt/", 0755);
            w.directory("./opt/unit/", 0755);
            w.file("./opt/unit/a", mode, "a");
        });
    };
    CHECK(import(debOf(gzipCompress(control), gzipCompress(data())), "crafted").ok);
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the permissions of /opt/unit/a", debOf(gzipCompress(control), gzipCompress(data(0600))));
    auto controlOf = [&](const std::string& text) { return gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, text); })); };
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the control file", debOf(controlOf(debControl(p) + "Multi-Arch: same\n"), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the processor all", debOf(controlOf(replaceAll(debControl(p), "amd64", "all")), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the scripts",
                         debOf(gzipCompress(tarOf([&](TarWriter& w) { w.directory("./", 0755); w.file("./control", 0644, debControl(p)); w.file("./postinst", 0755, "#!/bin/sh\n"); })),
                               gzipCompress(data())));
    // Owners and times that Kompou does not write.
    auto owned = data();
    owned.replace(3 * 512, 512, block({{0, "./opt/unit/a"}, {108, "0000764"}, {116, "0000764"}, {124, "00000000001"}, {136, "14524770400"}, {156, "0"}, {257, "ustar  "}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the owners, times or order", debOf(gzipCompress(control), gzipCompress(owned)));
    owned.replace(3 * 512, 1024, block({{0, "./opt/unit/a"}, {156, "1"}, {157, "./opt/b"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the kind of ./opt/unit/a", debOf(gzipCompress(control), gzipCompress(owned)));
    // Other compressions, named; and what is no .deb.
    CHECK_IMPORT_REFUSED("KOMPOU8001", "data.tar.xz is compressed with xz", debOf(gzipCompress(control), "\xFD" "7zXZ data", "control.tar.gz", "data.tar.xz"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "control.tar.zst is compressed with zstd", debOf("\x28\xB5\x2F\xFD data", "", "control.tar.zst", "data.tar.zst"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not compressed with gzip", debOf(control, gzipCompress(data()), "control.tar"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "unexpected member", debOf(gzipCompress(control), gzipCompress(data()), "control.tar.gz", "more"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "larger than 16 MB", debOf(gzipCompress(tarOf([](TarWriter& w) { w.file("./postinst", 0755, std::string(20 << 20, '\0')); })), gzipCompress(data())));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "no control or data archive", write("only.deb", readBytes(debOf(gzipCompress(control), "")).substr(0, 72)));

    // An .rpm with a signature: the same definition, and a note.
    const auto package = build(p, "rpm");
    auto rpm = readRpm(package);
    CHECK(!rpm.isSigned());
    rpm.signature.binary(268, "signature");
    const auto bytes = readBytes(package);
    auto r = import(write("signed.rpm", rpm.lead + rpm.signature.paddedBytes(kSignatureRegion) + rpm.header + bytes.substr(size_t(rpm.payload))), "signed");
    CHECK(r.ok && r.text.find("the package was signed") != std::string::npos);
    // One with another header: its release, its compression, a description of the build.
    auto changed = [&](const std::function<void(RpmHeader&)>& change) {
        auto h = *RpmHeader::parse(rpm.header, kHeaderRegion);
        change(h);
        RpmHeader none;
        none.int32(1000, {1});
        return write("changed.rpm", rpm.lead + none.paddedBytes(kSignatureRegion) + h.bytes(kHeaderRegion) + bytes.substr(size_t(rpm.payload)));
    };
    CHECK(import(changed([](RpmHeader&) {}), "unchanged").ok);
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the header)", changed([](RpmHeader& h) { h.string(1002, "2.fc45"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the header)", changed([](RpmHeader& h) { h.string(1007, "builder.example.com"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "compressed with zstd", changed([](RpmHeader& h) { h.string(1125, "zstd"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "the processor noarch", changed([](RpmHeader& h) { h.string(1022, "noarch"); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "(the time)", changed([](RpmHeader& h) { h.remove(1006); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a damaged list", changed([](RpmHeader& h) { h.remove(1048); }));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "does not match its SHA-256", write("digest.rpm", replaceAll(bytes, "A unit test", "A unit Test")));
}

void testDamaged() {
    // Whatever is changed, the import ends with a definition or with an error of its own, and writes nothing outside.
    std::mt19937 random(20261228);
    auto damage = [&](std::string s, size_t from) {
        const int changes = 1 + int(random() % 4);
        for (int i = 0; i < changes && s.size() > from; ++i) {
            const size_t at = from + random() % (s.size() - from);
            switch (random() % 4) {
            case 0: s[at] = char(random()); break;
            case 1: s[at] = '\xFF'; break;
            case 2: s.replace(at, std::min<size_t>(4, s.size() - at), std::string(std::min<size_t>(4, s.size() - at), random() % 2 ? '\0' : '\xFF')); break;
            default: s.resize(random() % 8 ? s.size() : at); break;
            }
        }
        return s;
    };
    auto p = productOf({{kFolder + "a.txt", "a"}, {kFolder + "near", "a.txt", 'l'}, {"/etc/unit.conf", "c"}});
    p.postinstall = "#!/bin/sh\nexit 0\n";
    p.description = "More\n\nabout it";
    const auto deb = readBytes(build(p, "deb")), rpm = readBytes(build(p, "rpm"));
    const auto control = debControlTar(p, kTime);
    std::string data;
    const auto debFile = readDeb(write("whole.deb", deb));
    readDebData(file("whole.deb"), debFile, [](auto&) {}, [](auto, auto) {}, [] {}, [&](const char* b, size_t n) { data.append(b, n); });
    auto parsed = readRpm(write("whole.rpm", rpm));
    RpmHeader none;
    none.int32(1000, {1});
    const auto start = parsed.lead + none.paddedBytes(kSignatureRegion);
    const auto kept = std::distance(fs::directory_iterator(g_work), {});
    size_t refused = 0, read = 0;
    auto check = [&](const std::string& name, const std::string& bytes) {
        std::error_code ec;
        const auto r = import(write(name, bytes), "damaged");
        ++(r.ok ? read : refused);
        CHECK(r.ok ? r.codes.empty() : r.codes == "KOMPOU8001 " || r.codes == "KOMPOU8004 ");
        fs::remove_all(g_work / "damaged", ec);
    };
    for (int i = 0; i < 700; ++i) {
        check("damaged.deb", damage(deb, 0));
        check("damaged.deb", readBytes(debOf(gzipCompress(damage(control, 0)), gzipCompress(data))));
        check("damaged.deb", readBytes(debOf(gzipCompress(control), gzipCompress(damage(data, 0)))));
        check("damaged.rpm", damage(rpm, 0));
        check("damaged.rpm", start + damage(parsed.header, 0) + rpm.substr(size_t(parsed.payload)));
    }
    std::printf("damaged packages: %zu refused, %zu read\n", refused, read);
    CHECK(refused > 1000 && std::distance(fs::directory_iterator(g_work), {}) <= kept + 3);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    g_work = fs::u8path(argv[1]);
    std::error_code ec;
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);
    const std::pair<const char*, void (*)()> tests[] = {
        {"tar", testTar}, {"header", testHeader}, {"import", testImport}, {"other tools", testOtherTools}, {"damaged packages", testDamaged}};
    for (auto& [name, run] : tests) {
        const int before = g_failures;
        try {
            run();
        } catch (const std::exception& e) {
            ++g_failures;
            std::fprintf(stderr, "%s: %s\n", name, e.what());
        }
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    if (!g_failures) fs::remove_all(g_work, ec);
    return g_failures ? 1 : 0;
}
