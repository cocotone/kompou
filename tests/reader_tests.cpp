// Unit tests of the readers of .pkg and .dmg files (core/Inflate, core/Xml, pkg/CpioReader, pkg/XarReader, pkg/Read,
// dmg/Read): what the writers make is read back, and files that are damaged or made to do harm are refused with
// std::runtime_error, quickly and without much memory. The crafted files are made here; damaged ones come from a fixed
// sequence of random numbers, so every run tests the same.
//
//   kompou_reader_tests <work dir>
#include "core/Bytes.h"
#include "core/Compress.h"
#include "core/Diagnostics.h"
#include "core/Inflate.h"
#include "core/Xml.h"
#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Read.h"
#include "dmg/Udif.h"
#include "pkg/Cpio.h"
#include "pkg/CpioReader.h"
#include "pkg/Read.h"
#include "pkg/Xar.h"
#include "pkg/XarReader.h"

#include <algorithm>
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
#include <vector>

namespace fs = std::filesystem;
using namespace kompou;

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

std::string be(uint64_t v, int size) {
    std::string s;
    while (size--) s += char(v >> (8 * size) & 0xFF);
    return s;
}

std::string base64(const std::string& in) {
    static const char* abc = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/";
    std::string out;
    uint32_t bits = 0;
    int count = 0;
    for (char c : in) {
        bits = bits << 8 | uint8_t(c);
        for (count += 8; count >= 6; count -= 6) out += abc[bits >> (count - 6) & 63];
    }
    if (count) out += abc[bits << (6 - count) & 63];
    return out;
}

// ------------------------------------------------------------------ core

std::string inflate(Inflater::Format format, const std::string& in, size_t piece, uint64_t* trailing = nullptr) {
    std::string out;
    Inflater inflater(format, [&](const char* p, size_t n) { out.append(p, n); });
    for (size_t at = 0; at < in.size(); at += piece) inflater.write(in.data() + at, std::min(piece, in.size() - at));
    inflater.finish();
    if (trailing) *trailing = inflater.trailing();
    return out;
}

void testInflater() {
    using F = Inflater::Format;
    std::string text;
    for (int i = 0; i < 50000; ++i) text += "line " + std::to_string(i * 7919 % 5000) + "\n";
    const std::string gz = gzipCompress(text), zl = zlibCompress(text);
    for (size_t piece : {size_t(1), size_t(4093), gz.size()}) CHECK(inflate(F::Gzip, gz, piece) == text);
    for (size_t piece : {size_t(1), size_t(777), zl.size()}) CHECK(inflate(F::Zlib, zl, piece) == text);
    CHECK(inflate(F::Gzip, gzipCompress(""), 1).empty());

    // A header with every optional field, one byte at a time and at once: FEXTRA, FNAME, FCOMMENT, FHCRC.
    std::string full = gz.substr(0, 3) + char(0x1E) + gz.substr(4, 6) + std::string("\x03\0abc", 5) + std::string("name\0", 5) +
                       std::string("a comment\0", 10) + "hc" + gz.substr(10);
    for (size_t piece : {size_t(1), size_t(13), full.size()}) CHECK(inflate(F::Gzip, full, piece) == text);
    CHECK_REFUSED("without an end", inflate(F::Gzip, gz.substr(0, 3) + char(0x08) + gz.substr(4, 6) + std::string(1 << 20, 'x'), 1 << 20));

    uint64_t trailing = 0;
    CHECK(inflate(F::Gzip, gz + "junk", 100, &trailing) == text && trailing == 4);
    CHECK(inflate(F::Zlib, zl + "junk!", zl.size() + 5, &trailing) == text && trailing == 5);

    auto changed = [](std::string s, size_t fromEnd) {
        s[s.size() - fromEnd] ^= 1;
        return s;
    };
    CHECK_REFUSED("checksum", inflate(F::Gzip, changed(gz, 8), 1000));
    CHECK_REFUSED("checksum", inflate(F::Gzip, changed(gz, 1), 1000));
    CHECK_REFUSED("checksum", inflate(F::Zlib, changed(zl, 1), 1000));
    CHECK_REFUSED("ends early", inflate(F::Gzip, gz.substr(0, gz.size() / 2), 1000));
    CHECK_REFUSED("ends early", inflate(F::Gzip, gz.substr(0, gz.size() - 1), 1000));
    CHECK_REFUSED("ends early", inflate(F::Zlib, "", 1));
    CHECK_REFUSED("not gzip", inflate(F::Gzip, "not gzip at all", 1));
}

void testXml() {
    auto root = xml::parse("\xEF\xBB\xBF<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n"
                           "<!DOCTYPE plist PUBLIC \"-//Apple//DTD PLIST 1.0//EN\" \"http://www.apple.com/DTDs/PropertyList-1.0.dtd\">\n"
                           "<!-- a comment --><a k='1' j=\"&lt;2&amp;&quot;\">t<b/>&#x41;&#66;<![CDATA[<raw>]]><!-- x -->"
                           "<b n=\"x\">in</b><c>&#x30AE;&#x1F600;</c></a>\n");
    CHECK(root.name == "a" && root.text == "tAB<raw>" && root.children.size() == 3);
    CHECK(root.attributeOr("k") == "1" && root.attributeOr("j") == "<2&\"" && root.attributeOr("none", "other") == "other");
    CHECK(!root.attribute("none") && !root.child("d"));
    CHECK(root.all("b").size() == 2 && root.all("b")[1]->text == "in");
    CHECK(root.child("c")->text == "\xE3\x82\xAE\xF0\x9F\x98\x80");
    CHECK(xml::parse("<!DOCTYPE x [<!ENTITY e \"a>b\">]><x/>").name == "x");
    CHECK(xml::trimmed(" \n a b\t") == "a b" && xml::trimmed(" \n").empty());

    for (auto* bad : {"", "text", "<a>", "<a", "<a><b></a>", "<a x=1/>", "<a x='1/>", "<a>&none;</a>", "<a>&#xD800;</a>", "<a>&#99999999;</a>",
                      "<a/><b/>", "<a><![CDATA[x</a>", "<a><!-- x</a>", "<!DOCTYPE a [", "<a x='1' x='2'/>"})
        CHECK_REFUSED("XML", xml::parse(bad));
    // Entities that the document declares are not used: no text that grows from entity to entity.
    CHECK_REFUSED("unknown entity", xml::parse("<!DOCTYPE x [<!ENTITY e \"eeee\">]><x>&e;</x>"));
    auto repeated = [](const std::string& s, size_t n) {
        std::string out;
        out.reserve(s.size() * n);
        while (n--) out += s;
        return out;
    };
    CHECK_REFUSED("too deep", xml::parse(repeated("<d>", 100000)));
    CHECK_REFUSED("too many elements", xml::parse("<a>" + repeated("<b/>", 310000) + "</a>"));
    std::string attributes;
    for (int i = 0; i < 1100; ++i) attributes += " a" + std::to_string(i) + "=''";
    CHECK_REFUSED("too many attributes", xml::parse("<a" + attributes + "/>"));
}

// ------------------------------------------------------------------ cpio

struct Archive {
    std::vector<pkg::CpioEntry> entries;
    std::vector<std::string> data;
    size_t ends = 0;
};

Archive readCpio(const std::string& bytes, size_t piece) {
    Archive a;
    pkg::CpioReader reader(
        [&](const pkg::CpioEntry& e) {
            a.entries.push_back(e);
            a.data.emplace_back();
        },
        [&](const char* p, size_t n) { a.data.back().append(p, n); }, [&] { ++a.ends; });
    for (size_t at = 0; at < bytes.size(); at += piece) reader.write(bytes.data() + at, std::min(piece, bytes.size() - at));
    reader.finish();
    return a;
}

std::string sampleCpio() {
    std::string out;
    pkg::CpioWriter w([&](const char* p, size_t n) { out.append(p, n); });
    w.directory(".", 040755, 0, 0, 1700000000);
    w.file("./a.txt", 0100644, 0, 80, 1700000000, "hello");
    w.link("./l", 0120755, 0, 0, 1700000000, "a.txt");
    w.file("./empty", 0100755, 501, 20, 1700000000, "");
    w.file("./big.bin", 0100644, 0, 0, 1700000000, std::string(100000, 'b'));
    w.finish();
    return out;
}

/// An entry of the newc format: 8 hex digits per field, the name and the data padded to 4 bytes.
std::string newc(const std::string& name, uint32_t mode, const std::string& data, uint32_t size = UINT32_MAX) {
    char h[111];
    std::snprintf(h, sizeof h, "070701%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X%08X", 1u, unsigned(mode), 0u, 0u, 1u, 1700000000u,
                  size == UINT32_MAX ? unsigned(data.size()) : unsigned(size), 0u, 0u, 0u, 0u, unsigned(name.size() + 1), 0u);
    std::string out = std::string(h, 110) + name + '\0';
    out.append((4 - out.size() % 4) % 4, '\0');
    out += data;
    out.append((4 - out.size() % 4) % 4, '\0');
    return out;
}

void testCpio() {
    const std::string odc = sampleCpio();
    for (size_t piece : {size_t(1), size_t(7), odc.size()}) {
        auto a = readCpio(odc, piece);
        CHECK(a.entries.size() == 5 && a.ends == 5);
        if (a.entries.size() != 5) continue;
        CHECK(a.entries[0].isDirectory() && a.entries[0].path == ".");
        CHECK(a.entries[1].isFile() && a.entries[1].path == "./a.txt" && a.data[1] == "hello");
        CHECK(a.entries[1].gid == 80 && a.entries[1].mtime == 1700000000);
        CHECK(a.entries[2].isLink() && a.data[2] == "a.txt");
        CHECK(a.entries[3].mode == 0100755 && a.entries[3].uid == 501 && a.data[3].empty());
        CHECK(a.data[4] == std::string(100000, 'b'));
    }
    const std::string end = newc("TRAILER!!!", 0, "");
    const std::string archive = newc(".", 040755, "") + newc("./x", 0100644, "abc") + newc("./longer-name", 0100600, "12345") + end;
    for (size_t piece : {size_t(1), size_t(3), archive.size()}) {
        auto a = readCpio(archive, piece);
        CHECK(a.entries.size() == 3 && a.ends == 3);
        if (a.entries.size() != 3) continue;
        CHECK(a.entries[1].path == "./x" && a.data[1] == "abc");
        CHECK(a.entries[2].path == "./longer-name" && a.data[2] == "12345" && a.entries[2].mode == 0100600);
    }
    CHECK(readCpio(archive + std::string(512, '\0'), 100).entries.size() == 3);  // padding to a block
    CHECK_REFUSED("after the end", readCpio(archive + newc("./hidden", 0100644, "x"), 100));
    CHECK_REFUSED("ends early", readCpio(odc.substr(0, odc.size() - 20), 100));
    CHECK_REFUSED("ends early", readCpio("", 1));
    CHECK_REFUSED("not a cpio archive", readCpio(std::string(200, 'x'), 100));
    CHECK_REFUSED("damaged name", readCpio(newc(std::string("./a\0b", 5), 0100644, "") + end, 100));
    CHECK_REFUSED("size of a name", readCpio(newc(std::string(5000, 'n'), 0100644, "") + end, 100));
    CHECK_REFUSED("too long", readCpio(newc("./l", 0120755, "x", 0x7FFFFFFF), 100));
}

// ------------------------------------------------------------------ xar and .pkg

/// A xar archive with this table of contents (without a checksum of it) and heap.
std::string xar(const std::string& toc, const std::string& heap = {}, uint64_t extracted = UINT64_MAX) {
    const std::string stored = zlibCompress(toc);
    return "xar!" + be(28, 2) + be(1, 2) + be(stored.size(), 8) + be(extracted == UINT64_MAX ? toc.size() : extracted, 8) + be(0, 4) + stored + heap;
}
std::string toc(const std::string& files) { return "<xar><toc>" + files + "</toc></xar>"; }
std::string xarFile(const std::string& name, uint64_t offset, uint64_t length, uint64_t size, const std::string& encoding = "application/octet-stream") {
    return "<file><name>" + name + "</name><type>file</type><data><offset>" + std::to_string(offset) + "</offset><length>" +
           std::to_string(length) + "</length><size>" + std::to_string(size) + "</size><encoding style=\"" + encoding + "\"/></data></file>";
}
std::string xarFolder(const std::string& name, const std::string& files) {
    return "<file><name>" + name + "</name><type>directory</type>" + files + "</file>";
}

std::vector<pkg::XarFile> samplePackage() {
    auto add = [](const std::string& path, const std::string& data, bool compress) {
        pkg::XarFile f;
        f.path = path;
        f.data = data;
        f.compress = compress;
        return f;
    };
    return {add("Distribution", "<installer-gui-script minSpecVersion=\"2\"/>", true), add("Resources/en.lproj/welcome.txt", "Welcome", true),
            add("Main.pkg/PackageInfo", "<pkg-info identifier=\"com.example.unit.main\"/>", true),
            add("Main.pkg/Scripts", gzipCompress(sampleCpio()), false), add("Main.pkg/Payload", std::string(3000, 'p'), false)};
}

void testXar() {
    CHECK(pkg::parseIsoTime("2023-11-14T22:13:20") == std::optional<int64_t>(1700000000));
    CHECK(pkg::parseIsoTime("2000-02-29T00:00:00.5Z") == std::optional<int64_t>(951782400));
    CHECK(pkg::parseIsoTime(pkg::isoTime(0)) == std::optional<int64_t>(0));
    CHECK(!pkg::parseIsoTime("yesterday"));

    const auto files = samplePackage();
    const std::string path = file("sample.pkg");
    pkg::writeXar(files, path, 1700000000);
    auto x = pkg::readXar(path);
    CHECK(x.creationTime == "2023-11-14T22:13:20" && !x.signature);
    CHECK(x.find("Main.pkg") && x.find("Main.pkg")->type == "directory" && !x.find("Nothing"));
    for (auto& f : files) {
        auto* e = x.find(f.path);
        CHECK(e && e->hasData && e->size == f.data.size());
        if (e) CHECK(pkg::readXarData(x, *e, 1 << 20) == f.data);
    }
    CHECK_REFUSED("larger than expected", pkg::readXarData(x, *x.find("Main.pkg/Payload"), 100));

    const std::string bytes = readBytes(path);
    auto changed = [&](size_t at) {
        std::string s = bytes;
        s[at] ^= 1;
        return write("changed.pkg", s);
    };
    auto damaged = pkg::readXar(changed(bytes.size() - 1));  // the Payload is last
    CHECK_REFUSED("checksum of Main.pkg/Payload", pkg::readXarData(damaged, *damaged.find("Main.pkg/Payload"), 1 << 20));
    CHECK_REFUSED("", pkg::readXar(changed(28 + 20)));
    CHECK_REFUSED("not a xar archive", pkg::readXar(write("text.pkg", "plain text, no archive, but long enough for a header")));
    CHECK_REFUSED("not a xar archive", pkg::readXar(write("empty.pkg", "")));
    CHECK_REFUSED("cannot read", pkg::readXar(file("none.pkg")));
    CHECK_REFUSED("ends early", pkg::readXar(write("short.pkg", bytes.substr(0, 60))));

    // Names in Base64, and names that lead out of the folder.
    CHECK(pkg::readXar(write("x.pkg", xar(toc("<file><name enctype=\"base64\">" + base64("caf\xC3\xA9") + "</name></file>")))).find("caf\xC3\xA9"));
    for (std::string name : {"..", ".", "", "a/b", "/etc"}) {
        CHECK_REFUSED("bad file name", pkg::readXar(write("x.pkg", xar(toc(xarFile(name, 0, 0, 0))))));
        CHECK_REFUSED("bad file name", pkg::readXar(write("x.pkg", xar(toc("<file><name enctype=\"base64\">" + base64(name) + "</name></file>")))));
    }
    CHECK_REFUSED("there twice", pkg::readXar(write("x.pkg", xar(toc(xarFile("a", 0, 0, 0) + xarFile("a", 0, 0, 0))))));

    // A table that takes up far more than the file: more than its header says, folders in folders, one long name in many paths.
    CHECK_REFUSED("larger than the header says", pkg::readXar(write("x.pkg", xar(std::string(50 << 20, ' '), "", 100))));
    CHECK_REFUSED("bad header", pkg::readXar(write("x.pkg", xar(toc(""), "", uint64_t(1) << 40))));
    std::string deep;
    for (int i = 0; i < 70; ++i) deep += "<file><name>d</name>";
    for (int i = 0; i < 70; ++i) deep += "</file>";
    CHECK_REFUSED("nested too deep", pkg::readXar(write("x.pkg", xar(toc(deep)))));
    std::string many;
    for (int i = 0; i < 90000; ++i) many += "<file><name>" + std::to_string(i) + "</name></file>";
    CHECK_REFUSED("too long together", pkg::readXar(write("x.pkg", xar(toc(xarFolder(std::string(1000, 'n'), many))))));

    // Data outside of the archive, larger or smaller than it says, with something after its end.
    auto read = [&](const std::string& entry, const std::string& heap) {
        auto a = pkg::readXar(write("x.pkg", xar(toc(entry), heap)));
        return pkg::readXarData(a, a.entries.at(0), 1 << 20);
    };
    const std::string zlib = "application/x-gzip", stored = zlibCompress("hello");
    CHECK(read(xarFile("a", 0, 5, 5), "hello") == "hello");
    CHECK(read(xarFile("a", 0, stored.size(), 5, zlib), stored) == "hello");
    CHECK(read(xarFile("a", 0, 0, 0, zlib), "").empty());
    CHECK_REFUSED("ends early", read(xarFile("a", 1, 5, 5), "hello"));
    CHECK_REFUSED("ends early", read(xarFile("a", 999999999999999999, 5, 5), "hello"));
    CHECK_REFUSED("bad offset", read(xarFile("a", UINT64_MAX, 5, 5), "hello"));
    CHECK_REFUSED("larger than the table", read(xarFile("a", 0, 5, 4), "hello"));
    CHECK_REFUSED("smaller than the table", read(xarFile("a", 0, 4, 5), "hello"));
    CHECK_REFUSED("after its end", read(xarFile("a", 0, stored.size() + 3, 5, zlib), stored + "abc"));
    CHECK_REFUSED("does not read", read(xarFile("a", 0, 5, 5, "application/x-bzip2"), "hello"));
    const std::string bomb = zlibCompress(std::string(16 << 20, '\0'));
    CHECK_REFUSED("larger than the table", read(xarFile("a", 0, bomb.size(), 100, zlib), bomb));
}

void testPackage() {
    pkg::writeXar(samplePackage(), file("sample.pkg"), 1700000000);
    const auto p = pkg::readPackage(file("sample.pkg"));
    CHECK(p.productArchive && p.distribution == samplePackage()[0].data);
    CHECK((p.resources == std::vector<std::pair<std::string, std::string>>{{"en.lproj/welcome.txt", "Welcome"}}));
    CHECK(p.components.size() == 1);
    if (p.components.size() == 1) {
        auto& c = p.components[0];
        CHECK(c.name == "Main.pkg" && c.payload && c.scripts && !c.bom);
        auto scripts = pkg::readArchivedFiles(p.xar, *c.scripts);
        CHECK(scripts.size() == 5 && scripts[1].entry.path == "./a.txt" && scripts[1].data == "hello");
        CHECK_REFUSED("Main.pkg/Payload: not a cpio archive", pkg::readArchivedFiles(p.xar, *c.payload));
    }
    CHECK_REFUSED("not an installer package", pkg::readPackage(write("x.pkg", xar(toc(xarFile("a", 0, 0, 0))))));

    // A component package alone, with archives of each kind.
    auto scriptsOf = [&](const std::string& archive) {
        std::vector<pkg::XarFile> files(2);
        files[0].path = "PackageInfo";
        files[0].data = "<pkg-info identifier=\"com.example.unit\"/>";
        files[1].path = "Scripts";
        files[1].data = archive;
        pkg::writeXar(files, file("component.pkg"), 0);
        auto alone = pkg::readPackage(file("component.pkg"));
        CHECK(!alone.productArchive && alone.components.size() == 1 && alone.components[0].name.empty());
        return pkg::readArchivedFiles(alone.xar, *alone.components.at(0).scripts);
    };
    const std::string cpio = sampleCpio();
    CHECK(scriptsOf(cpio).size() == 5);
    CHECK(scriptsOf(gzipCompress(cpio)).size() == 5);
    CHECK_REFUSED("pbzx", scriptsOf("pbzx" + std::string(100, '\0')));
    CHECK_REFUSED("bzip2", scriptsOf("BZh91AY&SY"));
    CHECK_REFUSED("xz", scriptsOf("\xFD" "7zXZ" + std::string(100, '\0')));
    CHECK_REFUSED("not a cpio archive", scriptsOf(""));
    CHECK_REFUSED("not a cpio archive", scriptsOf("070"));
    CHECK_REFUSED("ends early", scriptsOf("070707"));
    CHECK_REFUSED("after the end of the compressed archive", scriptsOf(gzipCompress(cpio) + gzipCompress(cpio)));

    // Small packages that would fill the memory: one large file, very many empty ones, resources that share their data.
    CHECK_REFUSED("larger than 64 MB", scriptsOf(gzipCompress(newc("./a", 0100644, std::string(70 << 20, '\0')) + newc("TRAILER!!!", 0, ""))));
    std::string empty;
    for (int i = 0; i < 140000; ++i) empty += newc("./a", 0100644, "");
    CHECK_REFUSED("larger than 64 MB", scriptsOf(gzipCompress(empty + newc("TRAILER!!!", 0, ""))));
    const std::string large = zlibCompress(std::string(30 << 20, '\0'));
    std::string shared;
    for (int i = 0; i < 1000; ++i) shared += xarFile(std::to_string(i), 0, large.size(), 30 << 20, "application/x-gzip");
    CHECK_REFUSED("256 MB together", pkg::readPackage(write("x.pkg", xar(toc(xarFile("Distribution", 0, 0, 0) + xarFolder("Resources", shared)), large))));
}

// ------------------------------------------------------------------ disk images

struct Row {
    uint32_t type;
    uint64_t sector, sectors, offset, length;
};
constexpr uint32_t kZlib = 0x80000005, kEnd = 0xFFFFFFFF;

std::string partition(const std::string& name, const std::string& table) {
    return "<dict><key>CFName</key><string>" + name + "</string><key>Data</key><data>" + base64(table) + "</data></dict>";
}
std::string chunkTable(uint64_t sectors, const std::vector<Row>& rows) {
    std::string t = "mish" + be(1, 4) + be(0, 8) + be(sectors, 8) + be(0, 8) + std::string(168, '\0') + be(rows.size(), 4);
    for (auto& r : rows) t += be(r.type, 4) + be(0, 4) + be(r.sector, 8) + be(r.sectors, 8) + be(r.offset, 8) + be(r.length, 8);
    return t;
}
std::string udif(const std::string& data, const std::string& partitions) {
    const std::string list = "<plist><dict><key>resource-fork</key><dict><key>blkx</key><array>" + partitions + "</array></dict></dict></plist>";
    std::string koly = "koly" + std::string(508, '\0');
    koly.replace(32, 8, be(data.size(), 8));
    koly.replace(216, 16, be(data.size(), 8) + be(list.size(), 8));
    return data + list + koly;
}

dmg::HfsVolume sampleVolume() {
    dmg::HfsVolume v;
    v.name = "Unit: \xE3\x82\xAE\xE3\x82\xBF\xE3\x83\xBC";
    v.time = 1700000000;
    std::string big;
    for (int i = 0; i < 700000; ++i) big += char('a' + uint32_t(i) * 7919 % 26);
    dmg::FinderWindow w;
    w.width = 600;
    w.height = 380;
    w.iconSize = 96;
    v.items = {{"Unit Synth.pkg", false, 0644, "", big},   {".background", true, 0755, "", "", true},
               {".background/back.png", false, 0644, "", "png"}, {"empty", false, 0600, "", ""},
               {"Folder", true, 0755, "", ""},             {"Folder/inner.txt", false, 0644, "", "inside"},
               {".DS_Store", false, 0644, "", dmg::dsStore(w), true}};
    return v;
}

std::string dataOf(dmg::DiskImage& image, const dmg::Volume& v, const dmg::VolumeFile& f) {
    std::string out;
    dmg::readFile(image, v, f, [&](const char* p, size_t n) { out.append(p, n); });
    return out;
}

void testDiskImage() {
    const auto written = sampleVolume();
    Diagnostics d;
    CHECK(dmg::writeHfs(written, file("volume.img"), d) && dmg::writeUdzo(file("volume.img"), file("x.dmg"), d));
    const std::string raw = readBytes(file("volume.img"));
    dmg::DiskImage image(file("x.dmg"));
    CHECK(image.size() == raw.size() && image.read(0, raw.size()) == raw);
    // Parts, across the ends of chunks and of zeros.
    const uint64_t chunk = dmg::kUdifChunkSectors * 512;
    for (uint64_t at : {uint64_t(1), chunk - 3, chunk, 2 * chunk - 1, uint64_t(raw.size()) - 5000}) CHECK(image.read(at, 4999) == raw.substr(size_t(at), 4999));
    CHECK(image.read(raw.size(), 0).empty());
    CHECK_REFUSED("ends early", image.read(raw.size() - 10, 11));
    CHECK_REFUSED("ends early", image.read(UINT64_MAX, 2));

    auto v = dmg::readHfs(image);
    CHECK(dmg::hfsName(v.name) == dmg::hfsName(written.name) && v.name.find(':') != std::string::npos);
    CHECK(v.files.size() == written.items.size());
    std::map<std::string, const dmg::VolumeFile*> byPath;
    for (auto& f : v.files) byPath[f.path] = &f;
    for (auto& item : written.items) {
        auto* f = byPath[item.path];
        CHECK(f && f->directory == item.directory && f->mode == item.mode && f->size == item.data.size() && f->refusal.empty());
        if (f && !f->directory) CHECK(dataOf(image, v, *f) == item.data);
    }
    CHECK(std::is_sorted(v.files.begin(), v.files.end(), [](auto& a, auto& b) { return a.path < b.path; }));

    // Changes to the raw volume: each is found, whatever the image around it.
    auto changed = [&](const std::function<void(std::string&)>& change) {
        std::string bytes = raw;
        change(bytes);
        write("changed.img", bytes);
        CHECK(dmg::writeUdzo(file("changed.img"), file("changed.dmg"), d));
        dmg::DiskImage other(file("changed.dmg"));
        return dmg::readHfs(other);
    };
    auto rename = [&](const std::string& from, const std::string& to) {  // names of ASCII, of the same length
        auto wide = [](const std::string& s) {
            std::string w;
            for (char c : s) w += std::string(1, '\0') + c;
            return w;
        };
        return [=](std::string& b) {
            for (size_t at = 0; (at = b.find(wide(from), at)) != std::string::npos; at += 2) b.replace(at, 2 * to.size(), wide(to));
        };
    };
    CHECK(changed(rename("empty", "other")).files.size() == written.items.size());
    CHECK_REFUSED("not Mac OS Extended", changed([](std::string& b) { b[1024] = 'X'; }));
    CHECK_REFUSED("APFS", changed([](std::string& b) { b.replace(32, 4, "NXSB"); }));
    CHECK_REFUSED("damaged header", changed([](std::string& b) { b.replace(1024 + 40, 4, be(4097, 4)); }));
    CHECK_REFUSED("too large", changed([](std::string& b) { b.replace(1024 + 272, 8, be(uint64_t(1) << 40, 8)); }));
    CHECK_REFUSED("shorter", changed([](std::string& b) { b.replace(1024 + 272, 8, be(60 << 20, 8)); }));
    const size_t catalog = size_t(bigEndianAt(raw, 1024 + 272 + 16, 4)) * 4096;
    const size_t leaf = catalog + size_t(bigEndianAt(raw, catalog + 24, 4)) * 4096;
    CHECK_REFUSED("an id twice", changed([&](std::string& b) { b.replace(leaf, 4, b.substr(catalog + 24, 4)); }));
    CHECK_REFUSED("not a leaf", changed([&](std::string& b) { b[leaf + 8] = 0; }));
    CHECK_REFUSED("damaged", changed([&](std::string& b) { b.replace(leaf + 10, 2, be(65535, 2)); }));
    CHECK_REFUSED("ends early", changed([&](std::string& b) { b.replace(leaf + 4094, 2, be(4090, 2)); }));

    // A file whose data is not where its record says.
    auto fork = [&](std::string& b) {  // of "Folder/inner.txt": 6 bytes in one block
        for (size_t at = 0; (at = b.find(be(6, 8), at)) != std::string::npos; ++at)
            if (bigEndianAt(b, at + 12, 4) == 1 && b.compare(at - 88, 2, be(2, 2)) == 0) return at;
        throw std::runtime_error("no fork");
    };
    auto innerOf = [&](const std::function<void(std::string&, size_t)>& change) {
        auto volume = changed([&](std::string& b) { change(b, fork(b)); });
        dmg::DiskImage other(file("changed.dmg"));
        for (auto& f : volume.files)
            if (f.path == "Folder/inner.txt") return dataOf(other, volume, f);
        return std::string("no file");
    };
    CHECK(innerOf([](std::string&, size_t) {}) == "inside");
    CHECK_REFUSED("more than eight pieces", innerOf([](std::string& b, size_t at) { b.replace(at + 12, 4, be(9, 4)); }));
    CHECK_REFUSED("shorter", innerOf([](std::string& b, size_t at) { b.replace(at, 8, be(uint64_t(1) << 60, 8)); }));
    CHECK_REFUSED("ends early", innerOf([](std::string& b, size_t at) { b.replace(at + 16, 4, be(0xFFFFFFF0, 4)); }));
    CHECK_REFUSED("hard link", innerOf([](std::string& b, size_t at) { b.replace(at - 88 + 48, 8, "hlnkhfs+"); }));
    CHECK_REFUSED("compressed by the file system", innerOf([](std::string& b, size_t at) { b[at - 88 + 41] = 0x20; }));
}

void testUdif() {
    // Raw chunks and zeros that no chunk names, out of order, in the partition with the volume.
    const std::string a(1024, 'a'), b(512, 'b'), z = zlibCompress(b);
    const auto table = chunkTable(1000, {{1, 8, 2, 0, 1024}, {kZlib, 2, 1, 1024, z.size()}, {0, 0, 1, 0, 0}, {0x7FFFFFFE, 0, 0, 0, 0}, {kEnd, 1000, 0, 0, 0}});
    write("x.dmg", udif(a + z, partition("Protective Master Boot Record (MBR : 0)", chunkTable(1, {})) + partition("disk image (Apple_HFS : 1)", table)));
    dmg::DiskImage image(file("x.dmg"));
    CHECK(image.size() == 512000);
    CHECK(image.read(0, 10 * 512) == std::string(1024, '\0') + b + std::string(5 * 512, '\0') + a);
    CHECK(image.read(9 * 512 + 500, 24) == std::string(12, 'a') + std::string(12, '\0'));

    auto open = [&](const std::string& bytes) { dmg::DiskImage(write("y.dmg", bytes)); };
    auto read = [&](uint64_t sectors, const std::vector<Row>& rows, const std::string& data) {
        dmg::DiskImage i(write("y.dmg", udif(data, partition("Apple_HFS", chunkTable(sectors, rows)))));
        return i.read(0, std::min<uint64_t>(i.size(), 4096));
    };
    CHECK(read(1, {{1, 0, 1, 0, 512}}, b) == b);
    CHECK_REFUSED("not a UDIF", open(std::string(1024, 't')));
    CHECK_REFUSED("not a disk image", open("short"));
    CHECK_REFUSED("encrypted", open("encrcdsa" + std::string(1024, '\0')));
    CHECK_REFUSED("APFS", open(udif("", partition("Apple_APFS", table) + partition("GPT", table))));
    CHECK_REFUSED("no Mac OS Extended volume", open(udif("", partition("MBR", table) + partition("GPT", table))));
    CHECK_REFUSED("more than one volume", open(udif(a + z, partition("Apple_HFS", table) + partition("Apple_HFSX", table))));
    std::string unnamed = udif("", "");
    CHECK_REFUSED("no list", open(unnamed.replace(unnamed.find("blkx"), 4, "none")));
    CHECK_REFUSED("LZFSE", read(1, {{0x80000007, 0, 1, 0, 10}}, b));
    CHECK_REFUSED("beyond the end", read(4, {{1, 3, 2, 0, 1024}}, a));
    CHECK_REFUSED("beyond the end", read(4, {{1, UINT64_MAX, 2, 0, 1024}}, a));  // a sum that overflows
    CHECK_REFUSED("ends early", read(2, {{1, 0, 2, UINT64_MAX - 100, 1024}}, a));
    CHECK_REFUSED("ends early", read(2, {{1, 0, 2, 5000, 1024}}, a));
    CHECK_REFUSED("overlap", read(4, {{1, 0, 2, 0, 1024}, {1, 1, 1, 0, 512}}, a));
    CHECK_REFUSED("larger than it says", read(1, {{kZlib, 0, 1, 0, zlibCompress(a).size()}}, zlibCompress(a)));
    CHECK_REFUSED("smaller than it says", read(3, {{kZlib, 0, 3, 0, zlibCompress(a).size()}}, zlibCompress(a)));
    CHECK_REFUSED("damaged list", read(1 << 20, {{kZlib, 0, 1 << 20, 0, z.size()}}, z));  // 512 MB in one chunk
    CHECK_REFUSED("damaged list", read(uint64_t(1) << 60, {}, ""));
    // A volume of 1 PB costs nothing.
    CHECK(read(uint64_t(1) << 41, {{0, 0, uint64_t(1) << 41, 0, 0}}, "") == std::string(4096, '\0'));
}

void testDsStore() {
    dmg::FinderWindow w;
    w.width = 600;
    w.height = 380;
    w.iconSize = 96;
    w.icons = {{"a.pkg", 100, 120}, {"b.pkg", 300, 120}};
    const std::string bytes = dmg::dsStore(w);
    auto s = dmg::readDsStore(bytes);
    CHECK(s.width == 600 && s.height == 380 && s.iconSize == 96);
    CHECK_REFUSED("not a .DS_Store", dmg::readDsStore("not a .DS_Store"));
    CHECK_REFUSED("not a .DS_Store", dmg::readDsStore(std::string(17 << 20, '\0')));
    // Values that are no size.
    auto window = [&](const std::string& bounds) {
        std::string b = bytes;
        const size_t at = b.find("{{200, 120}, {600, 380}}");
        CHECK(at != std::string::npos && bounds.size() == 24);
        return dmg::readDsStore(b.replace(at, 24, bounds));
    };
    CHECK(window("{{20.5, 12}, {601, 381}}").width == 601);
    CHECK(window("{{0, 0}, {99999999, 38}}").width == 0);
    CHECK(window("{{200, 120}, {-60, 380}}").width == 0);
    CHECK(window("                        ").width == 0);
    // A node whose two children are itself: read again and again, it would take 2^32 steps.
    std::string node = be(2, 4) + be(1, 4) + be(2, 4) + be(1, 4) + std::string("\0a", 2) + "vSrnlong" + be(1, 4);
    node.resize(64, '\0');
    const std::string info = be(3, 4) + be(0, 4) + be(2048 | 11, 4) + be(4096 | 5, 4) + be(4128 | 6, 4) + std::string(253 * 4, '\0') + be(1, 4) + "\4DSDB" + be(1, 4);
    std::string store = std::string(4224, '\0');
    store.replace(0, 12, "Bud1" + be(2048, 4) + be(2048, 4));
    store.replace(2048, info.size(), info);
    store.replace(4096, 4, be(2, 4));
    store.replace(4128, 64, node);
    store.resize(4300, '\0');
    CHECK_REFUSED("damaged", dmg::readDsStore(be(1, 4) + store));
}

// ------------------------------------------------------------------ damaged files

void testDamaged() {
    // Whatever is changed, a reader reads on or throws std::runtime_error.
    std::mt19937 random(20261226);
    auto damage = [&](std::string s) {
        const int changes = 1 + int(random() % 4);
        for (int i = 0; i < changes && !s.empty(); ++i) {
            const size_t at = random() % s.size();
            switch (random() % 4) {
            case 0: s[at] = char(random()); break;
            case 1: s[at] = '\xFF'; break;
            case 2: s.replace(at, std::min<size_t>(4, s.size() - at), std::string(std::min<size_t>(4, s.size() - at), random() % 2 ? '\0' : '\xFF')); break;
            default: s.resize(random() % 8 ? s.size() : at); break;
            }
        }
        return s;
    };
    size_t refused = 0, read = 0;
    auto check = [&](const std::function<void()>& f) {
        const std::string why = refusal(f);
        if (why == "<not refused>") ++read;
        else ++refused;
        CHECK(why.find("<another exception>") == std::string::npos);
    };
    const std::string cpio = sampleCpio().substr(0, 600), text = "<a b='1'><c>&amp;x</c><![CDATA[d]]><!-- e --><f/></a>", store = dmg::dsStore({});
    const std::string gz = gzipCompress(cpio);
    for (int i = 0; i < 20000; ++i) {
        check([&] { readCpio(damage(cpio), 64); });
        check([&] { xml::parse(damage(text)); });
        check([&] { inflate(Inflater::Format::Gzip, damage(gz), 64); });
        check([&] { dmg::readDsStore(damage(store)); });
    }
    // The structures inside the containers: the table of contents, the catalog.
    const std::string files = toc(xarFile("Distribution", 0, 5, 5) + xarFolder("Main.pkg", xarFile("PackageInfo", 0, 5, 5) + xarFile("Scripts", 5, gz.size(), gz.size())));
    dmg::HfsVolume small = sampleVolume();
    small.items.erase(small.items.begin());
    Diagnostics d;
    CHECK(dmg::writeHfs(small, file("small.img"), d));
    const std::string raw = readBytes(file("small.img"));
    const size_t catalog = size_t(bigEndianAt(raw, 1024 + 272 + 16, 4)) * 4096, leaf = catalog + size_t(bigEndianAt(raw, catalog + 24, 4)) * 4096;
    for (int i = 0; i < 1500; ++i) {
        check([&] {
            auto p = pkg::readPackage(write("fuzz.pkg", xar(damage(files), "hello" + gz)));
            for (auto& c : p.components)
                if (c.scripts) pkg::readArchivedFiles(p.xar, *c.scripts);
        });
        check([&] {
            std::string b = raw;
            const size_t at = i % 3 == 0 ? 1024 : i % 3 == 1 ? catalog : leaf;
            std::string part = damage(b.substr(at, 4096));
            part.resize(4096, '\0');
            b.replace(at, 4096, part);
            const uint64_t sectors = b.size() / 512;
            dmg::DiskImage image(write("fuzz.dmg", udif(b, partition("Apple_HFS", chunkTable(sectors, {{1, 0, sectors, 0, b.size()}})))));
            auto v = dmg::readHfs(image);
            for (auto& f : v.files)
                if (!f.directory && f.size < (1 << 20)) dataOf(image, v, f);
        });
        check([&] { dmg::DiskImage image(write("fuzz.dmg", udif(std::string(1024, 'a'), partition("Apple_HFS", damage(chunkTable(4, {{1, 0, 2, 0, 1024}, {kEnd, 4, 0, 0, 0}})))))); });
    }
    std::printf("damaged files: %zu refused, %zu read\n", refused, read);
    CHECK(refused > 1000 && read > 100);
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) return 2;
    g_work = fs::u8path(argv[1]);
    std::error_code ec;
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);
    const std::pair<const char*, void (*)()> tests[] = {
        {"inflater", testInflater}, {"xml", testXml},         {"cpio", testCpio}, {"xar", testXar},         {"package", testPackage},
        {"disk image", testDiskImage}, {"udif", testUdif}, {"ds_store", testDsStore}, {"damaged files", testDamaged}};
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
