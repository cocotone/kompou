// Unit tests of the readers of .pkg and .dmg files (core/Inflate, core/CpioReader, core/Xml, pkg/XarReader, pkg/Read,
// dmg/Read) and of `kompou import` of them (pkg/Import, pkg/OtherTools): what the writers make is read back, and files that are damaged or made to do harm are refused with
// std::runtime_error, quickly and without much memory. The crafted files are made here; damaged ones come from a fixed
// sequence of random numbers, so every run tests the same.
//
//   kompou_reader_tests <work dir>
#include "core/Bytes.h"
#include "core/Compress.h"
#include "core/CpioReader.h"
#include "core/Diagnostics.h"
#include "core/Inflate.h"
#include "core/Text.h"
#include "core/Xml.h"
#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Read.h"
#include "dmg/Udif.h"
#include "ir/Localization.h"
#include "pkg/Compare.h"
#include "pkg/Cpio.h"
#include "pkg/Import.h"
#include "pkg/Languages.h"
#include "pkg/LanguagesReader.h"
#include "pkg/OtherTools.h"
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
    std::vector<CpioEntry> entries;
    std::vector<std::string> data;
    size_t ends = 0;
};

Archive readCpio(const std::string& bytes, size_t piece) {
    Archive a;
    CpioReader reader(
        [&](const CpioEntry& e) {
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
    // Hard links: the file with the number `ino` and two names.
    auto linked = [](const std::string& name, const std::string& data, char ino) { return newc(name, 0100644, data).replace(13, 1, 1, ino).replace(38, 8, "00000002"); };
    CHECK_REFUSED("./b is a hard link whose data", readCpio(linked("./a", "", '7') + linked("./b", "abc", '7') + end, 100));
    CHECK_REFUSED("./b is a hard link whose data", readCpio(linked("./a", "abc", '7') + linked("./b", "", '7') + end, 100));
    CHECK(readCpio(linked("./a", "abc", '7') + linked("./b", "abc", '7') + linked("./c", "", '8') + linked("./d", "", '8') + end, 100).entries.size() == 4);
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

std::string dataOf(dmg::ImageReader& image, const dmg::Volume& v, const dmg::VolumeFile& f) {
    std::string out;
    dmg::readFile(image, v, f, [&](const char* p, size_t n) { out.append(p, n); });
    return out;
}

void testDiskImage() {
    const auto written = sampleVolume();
    Diagnostics d;
    CHECK(dmg::writeHfs(written, file("volume.img"), d) && dmg::writeUdzo(file("volume.img"), file("x.dmg"), d));
    const std::string raw = readBytes(file("volume.img"));
    dmg::ImageReader image(file("x.dmg"));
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
        dmg::ImageReader other(file("changed.dmg"));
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
        dmg::ImageReader other(file("changed.dmg"));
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
    dmg::ImageReader image(file("x.dmg"));
    CHECK(image.size() == 512000);
    CHECK(image.read(0, 10 * 512) == std::string(1024, '\0') + b + std::string(5 * 512, '\0') + a);
    CHECK(image.read(9 * 512 + 500, 24) == std::string(12, 'a') + std::string(12, '\0'));

    auto open = [&](const std::string& bytes) { dmg::ImageReader(write("y.dmg", bytes)); };
    auto read = [&](uint64_t sectors, const std::vector<Row>& rows, const std::string& data) {
        dmg::ImageReader i(write("y.dmg", udif(data, partition("Apple_HFS", chunkTable(sectors, rows)))));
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
            dmg::ImageReader image(write("fuzz.dmg", udif(b, partition("Apple_HFS", chunkTable(sectors, {{1, 0, sectors, 0, b.size()}})))));
            auto v = dmg::readHfs(image);
            for (auto& f : v.files)
                if (!f.directory && f.size < (1 << 20)) dataOf(image, v, f);
        });
        check([&] { dmg::ImageReader image(write("fuzz.dmg", udif(std::string(1024, 'a'), partition("Apple_HFS", damage(chunkTable(4, {{1, 0, 2, 0, 1024}, {kEnd, 4, 0, 0, 0}})))))); });
    }
    std::printf("damaged files: %zu refused, %zu read\n", refused, read);
    CHECK(refused > 1000 && read > 100);
}

// ------------------------------------------------------------------ kompou import

struct Item {
    std::string path, data;
    uint32_t mode = 0100644;
};
constexpr uint32_t kLink = 0120755;

pkg::XarFile archived(const std::string& path, const std::string& data) {
    pkg::XarFile f;
    f.path = path;
    f.data = data;
    return f;
}

/// The Distribution of a product with the feature Main in Main.pkg. `more` goes into it, `lines` into the outline.
std::string simpleDistribution(const std::string& more = {}, const std::string& lines = {}, const std::string& package = "Main.pkg") {
    return R"(<installer-gui-script minSpecVersion="2"><title>Unit</title>)" + more +
           R"(<choices-outline><line choice="com.example.unit.main"/>)" + lines + R"(</choices-outline>
        <choice id="com.example.unit.main" title="Main"><pkg-ref id="com.example.unit.main"/></choice>
        <pkg-ref id="com.example.unit.main">#)" + package + R"(</pkg-ref>
        <product id="com.example.unit" version="1.0.0"/></installer-gui-script>)";
}

std::string kompouInfo(const std::string& version = "9.9.9") { return "<pkg-info identifier=\"x\" generator-version=\"Kompou " + version + "\"/>"; }

/// A package that says that Kompou built it, with these items in the Payload of Main.
std::string unitPackage(const std::string& name, const std::vector<Item>& items, const std::string& distribution = simpleDistribution(),
                        std::vector<pkg::XarFile> more = {}, const std::string& folder = "Main.pkg") {
    std::string payload;
    pkg::CpioWriter cpio([&](const char* p, size_t n) { payload.append(p, n); });
    for (auto& i : items) cpio.file(i.path, i.mode, 0, 0, 0, i.data);
    cpio.finish();
    std::vector<pkg::XarFile> files{archived("Distribution", distribution), archived(folder + "/PackageInfo", kompouInfo()),
                                    archived(folder + "/Payload", payload)};
    for (auto& f : more) files.push_back(std::move(f));
    pkg::writeXar(files, file(name), 1700000000);
    return file(name);
}

struct Imported {
    bool ok = false;
    std::string codes;  // of the errors and warnings, each with a space after it
    pkg::ImportReport report;
    std::string text;  // the definition
    std::string message;
    bool says(const std::string& s) const {
        return std::any_of(report.notes.begin(), report.notes.end(), [&](auto& n) { return n.find(s) != std::string::npos; });
    }
};

/// Imports into the folder `out` of the work folder, which is emptied first unless `keep`.
Imported import(const std::string& package, const std::string& out, bool keep = false, const std::function<void(pkg::ImportOptions&)>& change = {}) {
    std::error_code ec;
    if (!keep) fs::remove_all(g_work / out, ec);
    pkg::ImportOptions opt;
    opt.packagePath = package;
    opt.outPath = file(out + "/installer.ts");
    opt.force = keep;
    if (change) change(opt);
    Imported r;
    Diagnostics d;
    r.ok = pkg::importPackage(opt, r.report, d);
    for (auto& i : d.items) {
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

std::string diskImage(const std::string& name, const std::vector<dmg::HfsItem>& items) {
    dmg::HfsVolume v;
    v.name = "Unit";
    v.items = items;
    Diagnostics d;
    CHECK(dmg::writeHfs(v, file("import.img"), d) && dmg::writeUdzo(file("import.img"), file(name), d));
    return file(name);
}

void testLanguages() {
    const std::map<std::string, std::string> texts{{"", ""}, {"a", "\"b\" \\ \n;"}, {"\\n = \"", "= ;\n"}};
    CHECK(pkg::readStringsFile(pkg::stringsFile({"en", "en-US", texts})) == texts);
    CHECK(pkg::readStringsFile("").empty());
    // The usual regions, or another one when the package has the usual one too.
    using Names = std::vector<std::string>;
    CHECK((pkg::culturesOf({"en", "ja", "de", "fr", "es", "pt", "zh-Hans", "zh-Hant", "sr-Latn"}) ==
           Names{"en-US", "ja-JP", "de-DE", "fr-FR", "es-ES", "pt-BR", "zh-CN", "zh-TW", "sr-Latn-RS"}));
    CHECK((pkg::culturesOf({"en", "de", "en-GB"}) == Names{"en-US", "de-DE", "en-GB"}));
    CHECK((pkg::culturesOf({"en", "en-US"}) == Names{"en-GB", "en-US"}));
    CHECK(pkg::culturesOf({}).empty());
    // What each culture of Windows becomes in a package comes back as a culture with the same name there.
    size_t cultures = 0;
    for (int sub = 1; sub < 0x20; ++sub)
        for (int primary = 1; primary < 0x100; ++primary) {
            ir::Culture c;
            if (!ir::cultureFromLcid(sub << 10 | primary, c) || c.name.find('_') != std::string::npos) continue;
            const auto name = pkg::languageName(c.name, {});
            std::string back;
            try {
                back = pkg::languageName(pkg::culturesOf({name}).at(0), {});
            } catch (const std::runtime_error& e) {
                back = e.what();
            }
            if (back != name) std::fprintf(stderr, "%s -> %s -> %s\n", c.name.c_str(), name.c_str(), back.c_str());
            CHECK(back == name);
            ++cultures;
        }
    CHECK(cultures > 100);
}

void testImport() {
    const std::string lib = "./Library/Unit/";
    auto r = import(unitPackage("plain.pkg", {{lib + "a.txt", "a"}, {lib + "run", "#!/bin/sh\n", 0104755}, {lib + "link", "a.txt", kLink}}), "plain");
    CHECK(r.ok && r.codes == "KOMPOU8007 " && r.report.files == 3 && r.report.time == 1700000000);  // no uninstaller
    CHECK(readBytes(file("plain/files/Main/Library/Unit/a.txt")) == "a");
    CHECK(r.text.find("identifier: \"com.example.unit\"") != std::string::npos);
    CHECK((fs::status(g_work / "plain/files/Main/Library/Unit/run").permissions() & fs::perms::set_uid) == fs::perms::none);
    if (!kWindows) CHECK(fs::read_symlink(g_work / "plain/files/Main/Library/Unit/link") == "a.txt");
    // Again into the same folder, over what is there; and not without --force.
    CHECK(import(file("plain.pkg"), "plain", true).ok);
    r = import(file("plain.pkg"), "plain", true, [](auto& o) { o.force = false; });
    CHECK(!r.ok && r.codes == "KOMPOU8002 ");

    // Folders whose names mean something else in a definition: folders of the systems, and a key that is none in JavaScript.
    std::vector<Item> named;
    for (auto* name : {"FontsFolder", "TARGETDIR", "LinuxOptFolder", "MacFontsFolder", "__proto__"}) named.push_back({"./Library/" + std::string(name) + "/a.txt", "a"});
    r = import(unitPackage("named.pkg", named), "named");
    CHECK(r.ok);
    for (auto* key : {"FontsFolder_2: {", "TARGETDIR_2: {", "LinuxOptFolder_2: {", "MacFontsFolder_2: {", "[\"__proto__\"]: {"}) CHECK(r.text.find(key) != std::string::npos);

    // Paths of a Payload that lead elsewhere.
    auto refused = [&](const char* name, const std::vector<Item>& items) { return unitPackage(std::string(name) + ".pkg", items); };
    for (auto* path : {"../evil", "./../evil", "./Library/../../evil", "/evil", "./Library//evil", "./Library/./evil", "evil", "./"})
        CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", refused("path", {{path, "evil"}}));
    for (auto* target : {"/etc/hosts", "../../..", "../../../evil", "a/../../../../evil", ""})
        CHECK_IMPORT_REFUSED("KOMPOU8001", "leads out of the package", refused("link", {{lib + "a", target, kLink}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file", refused("below", {{"./Library/a", "b", kLink}, {"./Library/a/evil", "evil"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file", refused("deep", {{"./Library/a/b/c/evil", "evil"}, {"./Library/a", "b"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "there twice", refused("twice", {{lib + "a", "1"}, {lib + "a", "2"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "special file", refused("device", {{lib + "a", "", 0020644}}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "at the root", refused("root", {{"./a", "1"}}));
    // Names that Windows takes as paths or devices are ordinary ones elsewhere.
    for (auto* name : {"..\\..\\evil", "C:evil", "NUL", "con.txt"}) {
        auto package = refused("name", {{lib + name, "evil"}});
        if (kWindows) CHECK_IMPORT_REFUSED("KOMPOU8004", "Windows does not allow", package);
        else CHECK(import(package, "name").ok && readBytes(file(std::string("name/files/Main/Library/Unit/") + name)) == "evil");
    }
    // "A" and "a" are one file on most Macs and on Windows, and so are the two ways to write an accent.
    for (auto& [one, other] : {std::pair<std::string, std::string>{"A", "a"}, {"\xC3\xA9", "e\xCC\x81"}})
        for (uint32_t mode : {0100644u, kLink}) {
            r = import(refused("case", {{lib + "x", "x"}, {lib + one, "x", mode}, {lib + other, "x", mode}}), "case");
            size_t there = 0;
            for (auto& e : fs::directory_iterator(g_work / "case/files/Main/Library/Unit")) there += !e.path().empty();
            CHECK(r.ok ? there == 3 || kWindows : r.codes == "KOMPOU8007 KOMPOU8004 " && r.message.find("the same file") != std::string::npos);
        }

    // Links that are in the output folder already.
    fs::create_directories(g_work / "outside");
    write("outside/kept.txt", "kept");
    std::error_code ec;
    for (auto* where : {"files", "files/Main/Library", "files/Main/Library/Unit/a.txt", "installer.ts"}) {
        fs::remove_all(g_work / "linked", ec);
        fs::create_directories((g_work / "linked" / where).parent_path());
        if (std::string(where).find('.') == std::string::npos) fs::create_directory_symlink(g_work / "outside", g_work / "linked" / where, ec);
        else fs::create_symlink(g_work / "outside/kept.txt", g_work / "linked" / where, ec);
        if (ec) break;  // Windows without the right to make them
        r = import(file("plain.pkg"), "linked", true);
        CHECK(!r.ok && r.codes.find("KOMPOU8004 ") != std::string::npos);
        CHECK(readBytes(file("outside/kept.txt")) == "kept" && std::distance(fs::directory_iterator(g_work / "outside"), {}) == 1);
    }

    // Far more data than the package has. The limit counts every item, so many small ones reach it too.
    const std::string zeros(3 << 20, '\0');
    pkg::writeXar({archived("Distribution", simpleDistribution()), archived("Main.pkg/PackageInfo", kompouInfo()),
                   archived("Main.pkg/Payload", gzipCompress(newc(lib + "zeros", 0100644, zeros) + newc("TRAILER!!!", 0, "")))},
                  file("large.pkg"), 0);
    auto limit = [](uint64_t bytes) { return [bytes](pkg::ImportOptions& o) { o.maxFiles = bytes, o.maxGrowth = 1; }; };
    r = import(file("large.pkg"), "large", false, limit(2 << 20));
    CHECK(!r.ok && r.codes == "KOMPOU8001 " && r.message.find("far more than the package") != std::string::npos && !fs::exists(g_work / "large"));
    CHECK(import(file("large.pkg"), "large", false, limit(4 << 20)).ok);
    std::vector<Item> many;
    for (int i = 0; i < 100; ++i) many.push_back({lib + std::to_string(i), ""});
    r = import(unitPackage("many.pkg", many), "many", false, limit(1000));
    CHECK(!r.ok && r.message.find("far more than the package") != std::string::npos);

    // The choices.
    auto withChoices = [&](const std::string& more, const std::string& lines, const std::string& package = "Main.pkg") {
        return unitPackage("choices.pkg", {{lib + "a", "a"}}, simpleDistribution(more, lines, package), {}, package);
    };
    const std::string b = R"(<choice id="com.example.unit.b" title="B"/>)";
    CHECK(import(withChoices(b, R"(<line choice="com.example.unit.b"/>)"), "choices").ok);
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a choice twice", withChoices(b, R"(<line choice="com.example.unit.b"><line choice="com.example.unit.b"/></line>)"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a choice twice", withChoices(b + b, ""));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "that is not there", withChoices("", R"(<line choice="com.example.unit.b"/>)"));
    const std::string again = R"(<choice id="com.example.unit.b" title="B"><pkg-ref id="com.example.unit.main"/></choice>)";
    CHECK_IMPORT_REFUSED("KOMPOU8001", "one package each", withChoices(again, R"(<line choice="com.example.unit.b"/>)"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not the id of a feature", withChoices("", "", "...pkg"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "not the id of a feature", withChoices("", "", "a b.pkg"));

    // The pages.
    auto withPage = [&](const std::string& name, const std::string& path) {
        return unitPackage("page.pkg", {{lib + "a", "a"}}, simpleDistribution("<welcome file=\"" + name + "\"/>"), {archived("Resources/" + path, "page")});
    };
    r = import(withPage("welcome.rtfd", "welcome.rtfd/TXT.rtf"), "page");
    CHECK(r.ok && readBytes(file("page/macos/welcome.rtfd/TXT.rtf")) == "page" && r.text.find("welcome: \"macos/welcome.rtfd\"") != std::string::npos);
    r = import(withPage("none.txt", "other.txt"), "page");
    CHECK(r.ok && r.says("left out: macos.pkg.welcome") && !fs::exists(g_work / "page/macos"));
    if (kWindows) CHECK_IMPORT_REFUSED("KOMPOU8004", "Windows does not allow", withPage("..\\evil.txt", "..\\evil.txt"));

    // A string of the package in a comment of the definition does not go on as code.
    for (std::string end : {"&#13;", "&#10;", "\xE2\x80\xA8", "\xE2\x80\xA9"}) {
        const auto info = kompouInfo("9" + end + "throw 1; //");
        std::string payload;
        pkg::CpioWriter cpio([&](const char* p, size_t n) { payload.append(p, n); });
        cpio.finish();
        pkg::writeXar({archived("Distribution", simpleDistribution()), archived("Main.pkg/PackageInfo", info), archived("Main.pkg/Payload", payload)},
                      file("comment.pkg"), 0);
        r = import(file("comment.pkg"), "comment");
        CHECK(r.ok && r.text.find("built by Kompou 9 throw 1; //") != std::string::npos);
    }

    // Files that are not a package of Kompou.
    CHECK_IMPORT_REFUSED("KOMPOU8001", "", write("text.pkg", "plain text"));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "", write("cut.pkg", readBytes(file("plain.pkg")).substr(0, 300)));

    // Several languages. A text that a language does not have is its key, as on the Mac.
    const std::string english = "\"Main\" = \"Main\";\n\"Unit\" = \"Unit\";\n";
    const std::string japanese = "\"Unit\" = \"\xE5\x8D\x98\xE4\xBD\x93 \\\"1\\\"\\\\\\n\xE2\x80\xA8\";\n";
    auto inLanguages = [&](const std::string& en, const std::string& other, const std::string& name = "ja", std::vector<pkg::XarFile> more = {}) {
        more.push_back(archived("Resources/en.lproj/Localizable.strings", en));
        more.push_back(archived("Resources/" + name + ".lproj/Localizable.strings", other));
        return unitPackage("languages.pkg", {{lib + "a", "a"}}, simpleDistribution("<license file=\"license.txt\"/>"), std::move(more));
    };
    const auto one = archived("Resources/en.lproj/license.txt", "one"), two = archived("Resources/ja.lproj/license.txt", "two");
    r = import(inLanguages(english, japanese, "ja", {one, two}), "languages");
    CHECK(r.ok && r.says("(en, ja): macos.pkg.cultures and strings/ have en-US, ja-JP"));
    CHECK(r.text.find("import { defineProduct, loc } from") != std::string::npos && r.text.find("name: loc(\"ProductName\")") != std::string::npos);
    CHECK(r.text.find("license: loc(\"License\")") != std::string::npos && r.text.find("MainTitle") == std::string::npos);
    CHECK(readBytes(file("languages/macos/en/license.txt")) == "one" && readBytes(file("languages/macos/ja/license.txt")) == "two");
    ir::Culture ja;
    ir::StringFile strings;
    Diagnostics ds;
    CHECK(ir::cultureFromName("ja-JP", ja) && ir::loadStringFile(file("languages/strings"), ja, strings, ds) && ds.items.empty());
    CHECK((strings.strings == std::map<std::string, std::string>{{"ProductName", "\xE5\x8D\x98\xE4\xBD\x93 \"1\"\\\n\xE2\x80\xA8"}, {"License", "macos/ja/license.txt"}}));
    r = import(inLanguages(english, japanese, "ja", {one}), "languages");
    CHECK(r.ok && r.says("left out: macos.pkg.license, whose file is not in the package in every language") && r.text.find("license:") == std::string::npos);
    r = import(inLanguages(english, english), "languages");  // nothing differs
    CHECK(r.ok && !fs::exists(g_work / "languages/strings") && r.text.find("cultures: [\"en-US\", \"ja-JP\"]") != std::string::npos);
    for (auto* name : {"xx", "ja-JP", "a/ja", "Ja"}) CHECK_IMPORT_REFUSED("KOMPOU8001", "no culture is known", inLanguages(english, japanese, name));
    for (auto* bad : {"\"a\"", "\"a\" = \"b", "\"a\" = \"b\"", "/* a comment */", "\"a\" = \"b\";"})
        CHECK_IMPORT_REFUSED("KOMPOU8001", "as Kompou writes it", inLanguages(english, bad));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a text twice", inLanguages(english, english + english));

    // The uninstaller: that of the product, and no other.
    auto uninstallerOf = [&](const std::string& name, const std::string& id) {
        const std::string text = "#!/bin/sh\nshared='Library\nLibrary/Unit'\\''s\nOpt\nOpt/Unit'\nkept=''\n";
        std::string scripts;
        pkg::CpioWriter cpio([&](const char* p, size_t n) { scripts.append(p, n); });
        cpio.file("./postinstall", 0100755, 0, 0, 0, text);
        cpio.file("./uninstall", 0100755, 0, 0, 0, "#!/bin/sh\necho hook\n");
        cpio.finish();
        pkg::writeXar({archived("Distribution", "<installer-gui-script><title>Unit (Uninstall)</title><product id=\"" + id + ".uninstaller\"/></installer-gui-script>"),
                       archived("uninstaller.pkg/PackageInfo", kompouInfo()), archived("uninstaller.pkg/Scripts", scripts)}, file(name), 0);
        return file(name);
    };
    unitPackage("unit.pkg", {{"./Opt/Unit/a", "a"}});
    CHECK_IMPORT_REFUSED("KOMPOU8008", "the uninstaller of a product", uninstallerOf("Uninstall unit.pkg", "com.example.unit"));
    r = import(file("unit.pkg"), "unit");
    CHECK(r.ok && r.codes.empty() && r.report.uninstaller == file("Uninstall unit.pkg"));
    CHECK(readBytes(file("unit/macos/uninstall")) == "#!/bin/sh\necho hook\n");
    CHECK(r.text.find(": \"/Opt/Unit\"") != std::string::npos && r.text.find(": \"/Library/Unit's\"") != std::string::npos);
    CHECK(r.text.find("\"/Opt\"") == std::string::npos);  // only the deepest folder
    const auto other = uninstallerOf("Uninstall other.pkg", "com.example.other");
    r = import(file("unit.pkg"), "unit", false, [&](auto& o) { o.uninstallerPath = other; });
    CHECK(r.ok && r.codes == "KOMPOU8007 " && r.message.find("not the uninstaller of com.example.unit") != std::string::npos);
    CHECK(!fs::exists(g_work / "unit/macos") && r.text.find("uninstaller:") == std::string::npos);
    fs::remove(g_work / "Uninstall unit.pkg", ec);
    fs::create_symlink(g_work / "Uninstall other.pkg", g_work / "Uninstall unit.pkg", ec);
    if (!ec) CHECK(import(file("unit.pkg"), "unit").message.find("was not found") != std::string::npos);

    // Disk images. Both the .pkg and the window can have a picture with the same name.
    dmg::FinderWindow w;
    w.width = 600;
    w.height = 380;
    w.iconSize = 96;
    const auto pictures = unitPackage("pictures.pkg", {{lib + "a", "a"}}, simpleDistribution("<background file=\"background.png\"/>"),
                                      {archived("Resources/background.png", "of the package")});
    const dmg::HfsItem package{"Unit.pkg", false, 0644, pictures, ""}, folder{".background", true, 0755, "", "", true};
    r = import(diskImage("unit.dmg", {package, folder, {".background/background.png", false, 0644, "", "of the window"},
                                      {".DS_Store", false, 0644, "", dmg::dsStore(w), true}}), "dmg");
    CHECK(r.ok && r.codes.empty() && r.report.diskImage);
    CHECK(readBytes(file("dmg/macos/background.png")) == "of the package" && readBytes(file("dmg/macos/dmg/background.png")) == "of the window");
    CHECK(r.text.find("window: { width: 600, height: 380 }") != std::string::npos && r.text.find("iconSize: 96") != std::string::npos);
    CHECK(r.text.find("uninstaller: false") != std::string::npos);
    r = import(diskImage("store.dmg", {package, {".DS_Store", false, 0644, "", "damaged", true}}), "dmg");
    CHECK(r.ok && r.says(".DS_Store of the disk image cannot be read"));
    if (kWindows)
        CHECK_IMPORT_REFUSED("KOMPOU8004", "Windows does not allow",
                             diskImage("picture.dmg", {package, folder, {".background/..\\..\\evil.png", false, 0644, "", "evil"}}));
    CHECK_IMPORT_REFUSED("KOMPOU8006", "an application to drag", diskImage("app.dmg", {{"Unit.app", true, 0755}}));
    CHECK_IMPORT_REFUSED("KOMPOU8006", "no installer package", diskImage("none.dmg", {{"readme.txt", false, 0644, "", "x"}}));
    Diagnostics d;
    write("zeros.img", std::string(64 * 1024, '\0'));
    CHECK(dmg::writeUdzo(file("zeros.img"), file("zeros.dmg"), d));
    CHECK_IMPORT_REFUSED("KOMPOU8010", "", file("zeros.dmg"));
}

// ------------------------------------------------------------------ kompou import of packages of other tools

/// A component package as another tool writes it.
struct OtherComponent {
    std::string folder, attributes;  // of its PackageInfo
    std::vector<Item> payload, scripts;
    std::string inside;  // elements of its PackageInfo
};

std::string cpioOf(const std::vector<Item>& items, uint32_t owner = 0) {
    std::string out;
    pkg::CpioWriter cpio([&](const char* p, size_t n) { out.append(p, n); });
    for (auto& i : items) cpio.file(i.path, i.mode, owner, 0, 0, i.data);
    cpio.finish();
    return out;
}

/// `distribution`: "" for a component package alone.
std::string otherPackage(const std::string& name, const std::string& distribution, const std::vector<OtherComponent>& components,
                         std::vector<pkg::XarFile> more = {}, const std::string& tool = "InstallCmds-1 (1A1)") {
    std::vector<pkg::XarFile> files;
    if (!distribution.empty()) files.push_back(archived("Distribution", "<installer-gui-script>" + distribution + "</installer-gui-script>"));
    for (auto& c : components) {
        const std::string folder = c.folder.empty() ? "" : c.folder + "/";
        files.push_back(archived(folder + "PackageInfo", "<pkg-info " + c.attributes + " generator-version=\"" + tool + "\">" + c.inside + "</pkg-info>"));
        if (!c.payload.empty()) files.push_back(archived(folder + "Payload", gzipCompress(cpioOf(c.payload))));
        if (!c.scripts.empty()) files.push_back(archived(folder + "Scripts", gzipCompress(cpioOf(c.scripts))));
    }
    for (auto& f : more) files.push_back(std::move(f));
    pkg::writeXar(files, file(name), 1700000000);
    return file(name);
}

/// A choice with these packages.
std::string choice(const std::string& id, const std::string& attributes, const std::vector<std::string>& packages) {
    std::string out = "<choice id=\"" + id + "\" " + attributes + ">";
    for (auto& p : packages) out += "<pkg-ref id=\"" + p + "\"/>";
    return out + "</choice>";
}

void testOtherTools() {
    constexpr uint32_t kFolder = 0040755, kRun = 0100755;
    const std::string sh = "#!/bin/sh\n";
    auto has = [](const Imported& r, const std::string& s) { return r.text.find(s) != std::string::npos; };

    // As productbuild writes it: a choice "default" around the others, which are hidden; a name with a space.
    const std::string refs = R"(<pkg-ref id="com.example.app" version="2.10" onConclusion="none">#My%20App.pkg</pkg-ref><pkg-ref id="com.example.app"><bundle-version/></pkg-ref>)";
    const OtherComponent app{"My App.pkg", R"(identifier="com.example.app" version="2.10" install-location="/Applications/")",
                             {{".", "", kFolder}, {"./My.app", "", kFolder}, {"./My.app/run", sh, kRun}, {"./My.app/data", "d"}}, {}};
    auto r = import(otherPackage("synthesized.pkg", refs + R"(<options customize="never" hostArchitectures="x86_64,arm64"/><choices-outline><line choice="default"><line choice="com.example.app"/></line></choices-outline><choice id="default"/>)" +
                                                        choice("com.example.app", "visible=\"false\"", {"com.example.app"}), {app}), "other");
    CHECK(r.ok && r.codes.empty() && r.report.features == 1 && r.report.files == 2 && r.report.otherTool == "InstallCmds-1 (1A1)");
    CHECK(has(r, "My_App: { display: \"hidden\" }") && has(r, "name: \"synthesized\"") && has(r, "version: \"2.10\""));
    CHECK(has(r, "packageIdentifiers: { My_App: \"com.example.app\" }") && has(r, "hostArchitectures: [\"x86_64\", \"arm64\"]"));
    CHECK(has(r, "kompou diff synthesized.pkg rebuilt.pkg") && !has(r, "SOURCE_DATE_EPOCH"));
    CHECK(readBytes(file("other/files/My_App/Applications/My.app/run")) == sh && r.says("installed into a folder") && r.says("no title"));

    // A component package alone; a tool that writes paths without "./", with "/" after folders, and folders twice.
    r = import(otherPackage("alone.pkg", "", {{"", "identifier=\"com.example.lib_x\" version=\"3\"",
                                               {{"Library/", "", kFolder}, {"Library", "", kFolder}, {"Library/Unit/a", "a"}, {"./Library/Unit/empty/", "", kFolder}}, {}}}), "other");
    CHECK(r.ok && r.codes.empty() && has(r, "Main: {}") && has(r, "identifier: \"com.example.lib-x\"") && has(r, "Main: \"com.example.lib_x\""));
    CHECK(readBytes(file("other/files/Main/Library/Unit/a")) == "a" && has(r, "directory: \"empty\""));
    CHECK(import(otherPackage("nameless.pkg", "", {{"", "", {{"./Library/a", "a"}}, {}}}, {}, ""), "other").report.otherTool == "a tool without a name");

    // The choices: a group, a choice with several packages, packages in two choices or in none, a choice without files.
    const std::vector<OtherComponent> four{{"a.pkg", R"(identifier="com.example.a" version="1.2")", {{"./Library/a", "a"}}, {}},
                                           {"b.pkg", R"(identifier="com.example.b" version="1.10b3")", {{"./Library/b", "b"}}, {{"./postinstall", sh, kRun}, {"./._postinstall", "x"}, {"./tool/x", "x"}}},
                                           {"c.pkg", R"(identifier="com.example.c$" version="1.9" install-location="/usr/local")", {{"./lib/c", "c"}}, {}},
                                           {"d.pkg", R"(identifier="com.example.d" version="1")", {}, {{"./preinstall", sh, kRun}}},
                                           {"e.pkg", R"(identifier="com.example.e" version="1")", {{"./Library/e", "e"}}, {}}};
    std::string all;
    for (std::string x : {"a", "b", "c", "d", "e"}) all += "<pkg-ref id=\"" + x + "\">#" + x + ".pkg</pkg-ref>";
    const std::string tree = all + "<title>Four</title><product id=\"com.example.four\" version=\"5\"/>" +
        R"(<choices-outline ui="SoftwareUpdate"><line choice="b"/></choices-outline><choices-outline><line choice="group"><line choice="a"/><line choice="bc"/></line><line choice="d"/><line choice="none"/><line choice="gone"/><line choice="a"/></choices-outline>)" +
        choice("group", "title=\"A group\"", {}) + choice("a", "title=\"A\" start_enabled=\"false\"", {"a"}) +
        choice("bc", "title=\"Both\" start_selected=\"false\"", {"b", "c", "a"}) + choice("d", "title=\"D\" start_visible=\"false\"", {"d"}) + choice("none", "title=\"None\"", {});
    r = import(otherPackage("four.pkg", tree, four), "other");
    CHECK(r.ok && r.codes == "KOMPOU8014 KOMPOU8011 " && r.report.features == 5);
    CHECK(has(r, "A_group: { title: \"A group\" }") && has(r, "a: { parent: \"A_group\", title: \"A\", allowAbsent: false }"));
    CHECK(has(r, "Both: { parent: \"A_group\", level: 2 }") && has(r, "b: { parent: \"Both\", level: 2 }") && has(r, "c: { parent: \"Both\", level: 2 }"));
    CHECK(r.says("no choice installs: e.pkg") && r.says("of the first one only: a.pkg") && r.says("install no files: None") && r.says("without files, which leave no receipt in the definition: d.pkg"));
    CHECK(has(r, "version: \"1.10\"") && r.message.find("another version than they have: a.pkg 1.2 -> 1.10, b.pkg 1.10b3 -> 1.10, c.pkg 1.9 -> 1.10\n") != std::string::npos && r.says("a.pkg 1.2 -> 1.10") && r.says("the product has the version 5"));
    CHECK(has(r, "packageIdentifiers: { a: \"com.example.a\", b: \"com.example.b\" }") && r.says("c.pkg (com.example.c$)"));
    CHECK(has(r, ": \"/usr/local\"") && readBytes(file("other/files/c/usr/local/lib/c")) == "c");
    // The scripts are there, but not run; not the attributes of the files.
    CHECK(readBytes(file("other/macos/scripts/b/postinstall")) == sh && readBytes(file("other/macos/scripts/b/tool/x")) == "x");
    CHECK(readBytes(file("other/macos/scripts/d/preinstall")) == sh && !fs::exists(g_work / "other/macos/scripts/b/._postinstall") && !has(r, "postinstall:"));
    CHECK(r.message.find("macos/scripts/b (postinstall), macos/scripts/d (preinstall)") != std::string::npos);
    if (!kWindows) CHECK((fs::status(g_work / "other/macos/scripts/b/postinstall").permissions() & fs::perms::owner_exec) != fs::perms::none);
    // One package alone gets another version only when a definition cannot have its own.
    for (auto& [version, now] : {std::pair<std::string, std::string>{"1.2b3", "1.2"}, {"1.2.3.4.5", "1.2.3.4"}, {"v1", "0"}, {"", "0"}, {"2026.12.27", ""}, {"1.02", ""}, {"0", ""}}) {
        r = import(otherPackage("version.pkg", "", {{"", "identifier=\"com.example.v\" version=\"" + version + "\"", {{"./Library/a", "a"}}, {}}}), "other");
        CHECK(r.ok && r.codes == (now.empty() ? "" : "KOMPOU8014 ") && has(r, "version: \"" + (now.empty() ? version : now) + "\""));
    }
    // Without choices, every package is installed. The ids do not clash with those of Kompou's packages, nor "." with "_".
    r = import(otherPackage("nochoice.pkg", all, {{"uninstaller.pkg", "", {{"./Library/a", "a"}}, {}}, {"x.y.pkg", "", {{"./Library/b", "b"}}, {}}, {"x_y.pkg", "", {{"./Library/c", "c"}}, {}}}), "other");
    CHECK(r.ok && has(r, "uninstaller_2: {}") && has(r, "x.y\": {}") && has(r, "x_y_2: {}"));

    // What a definition cannot have is left out, with a warning, and what it says of a file goes with it.
    const std::string u = "./Library/Unit/";
    r = import(otherPackage("items.pkg", "", {{"", "identifier=\"com.example.items\" version=\"1\"",
                                               {{u + "a", "a"}, {u + "ok", "a", kLink}, {u + "dir/up", "../a", kLink}, {u + "abs", "/etc/hosts", kLink}, {u + "._abs", "x"}, {u + "out", "../../../x", kLink},
                                                {u + "lost", "none", kLink}, {u + "self", ".", kLink}, {u + "loop", "loop", kLink}, {u + "via", "abs", kLink}, {u + "only/x", "/x", kLink}, {u + "only2", "only", kLink}, {u + "null", "", 0020644}, {"./root", "r"}}, {}}}), "other");
    CHECK(r.ok && r.codes == "KOMPOU8012 " && r.report.files == 3 && r.message.find("without 10 items") != std::string::npos && r.message.find("and 5 more") != std::string::npos);
    for (auto* gone : {"abs", "._abs", "out", "lost", "self", "loop", "via", "null", "root", "x", "only2"}) CHECK(!has(r, std::string("/") + gone + "\""));
    // What leads elsewhere is still refused, and so is a damaged package.
    auto one = [&](const Item& item, const std::string& location = "/") {
        return otherPackage("one.pkg", "", {{"", "identifier=\"com.example.one\" install-location=\"" + location + "\"", {item, {u + "z", "z"}}, {}}});
    };
    for (auto* path : {"../evil", "./../evil", "/evil", "./Library//evil", "./Library/./evil", "Library/../../evil", "./"}) CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", one({path, "evil"}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "there twice", one({u + "z", "evil"}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "below a file", one({u + "z/evil", "evil"}));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad install-location", one({u + "a", "a"}, "/Library/../.."));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "too long", one({u + "a", "a"}, "/" + std::string(1100, 'a')));
    CHECK_IMPORT_REFUSED("KOMPOU8001", "a bad path", otherPackage("script.pkg", "", {{"", "", {{u + "a", "a"}}, {{"../evil", "evil"}}}}));
    // The scripts count for the limit too.
    r = import(otherPackage("zeros.pkg", "", {{"", "", {{u + "a", "a"}}, {{"./postinstall", std::string(3 << 20, '\0')}}}}), "zeros", false,
               [](pkg::ImportOptions& o) { o.maxFiles = 2 << 20, o.maxGrowth = 1; });
    CHECK(!r.ok && r.message.find("far more than the package") != std::string::npos && !fs::exists(g_work / "zeros"));

    // Modes and owners that Kompou does not write are named, a set-user-ID bit first.
    r = import(otherPackage("modes.pkg", "", {{"", "", {{u + "a", "a", 0100755}, {u + "b", sh, 0100755}, {u + "su", sh, 0104755}, {"./Applications", "", 0040775}}, {}}}), "other");
    CHECK(r.ok && r.says("/Library/Unit/su 4755 0:0 -> 0755 0:0, /Library/Unit/a 0755 0:0 -> 0644 0:0") && !r.says("/Library/Unit/b "));

    // Folders: for one user there are no launch daemons.
    const std::string home = R"(<domains enable_currentUserHome="true" enable_localSystem="true"/><pkg-ref id="x">x.pkg</pkg-ref>)" + std::string("<choices-outline><line choice=\"x\"/></choices-outline>") + choice("x", "", {"x"});
    r = import(otherPackage("home.pkg", home, {{"x.pkg", "", {{u + "a", "a"}}, {}}}), "other");
    CHECK(r.ok && has(r, "scope: \"perUserOrMachine\""));
    r = import(otherPackage("daemon.pkg", home, {{"x.pkg", "", {{"./Library/LaunchDaemons/a", "a"}}, {}}}), "other");
    CHECK(r.ok && !has(r, "scope:") && r.says("only for the computer"));
    r = import(otherPackage("folders.pkg", "", {{"", "", {{"./Users/Shared/U/a", "a"}, {"./private/etc/u/a", "a"}, {"./opt/u", "", kFolder}}, {}}}), "other");
    CHECK(r.ok && has(r, "\"/Users/Shared\"") && has(r, "\"/private/etc\"") && has(r, "\"/opt\""));

    // Rules and checks of the package.
    r = import(otherPackage("rules.pkg", R"x(<installation-check script="ok()"/><script>function ok() { return true; }</script><volume-check><allowed-os-versions><os-version min="12.3" before="14"/></allowed-os-versions></volume-check>
                                <options hostArchitectures="i386,arm64"/><background file="b.png" alignment="here" scaling="tofit"/><product id="com.example.my_app"/><choices-outline><line choice="x"/></choices-outline>)x" +
                                choice("x", "selected=\"my.choice.enabled\" customLocation=\"/Applications\"", {"x"}) + "<pkg-ref id=\"x\" onConclusion=\"RequireRestart\">x.pkg<must-close><app id=\"a\"/></must-close></pkg-ref>",
                            {{"x.pkg", "relocatable=\"true\" postinstall-action=\"logout\"", {{u + "a", "a"}}, {}}}, {archived("Resources/b.png", "b")}), "other");
    CHECK(r.ok && has(r, "minimumSystemVersion: \"12.3\"") && has(r, "hostArchitectures: [\"arm64\"]") && has(r, "identifier: \"com.example.my-app\"") && has(r, "scaling: \"tofit\""));
    for (auto* what : {"JavaScript", "conditions on the Mac", "hostArchitectures i386", "alignment 'here'", "(RequireRestart, logout)", "must-close", "customLocation", "rules for the bundles", "my_app has other characters"}) CHECK(r.says(what));
    CHECK(readBytes(file("other/macos/scripts/Distribution.xml")).find("function ok()") != std::string::npos);

    // Languages: old names of folders, UTF-16, comments; a page that one language does not have.
    std::string utf16 = "\xFF\xFE";
    for (char c : std::string("/* c */ APP = \"App\";")) utf16 += {c, '\0'};
    const std::string shown = R"(<title>APP</title><license file="l.txt"/><readme file="r.txt"/><welcome file="none.txt"/><choices-outline><line choice="x"/></choices-outline><pkg-ref id="x">#x.pkg</pkg-ref>)" + choice("x", "title=\"APP\"", {"x"});
    const OtherComponent x{"x.pkg", "identifier=\"com.example.x\" version=\"1\"", {{u + "a", "a"}}, {}};
    r = import(otherPackage("languages2.pkg", shown, {x}, {archived("Resources/Japanese.lproj/Localizable.strings", "\"APP\" = \"\xE3\x82\xA2\\U30d7\";"), archived("Resources/English.lproj/Localizable.strings", utf16),
                                                           archived("Resources/English.lproj/l.txt", "en"), archived("Resources/r.txt", "all"), archived("Resources/xx.lproj/l.txt", "?"),
                                                           archived("Resources/en.lproj/l.txt", "again"), archived("Resources/fr.lproj/other.txt", "?")}), "other");
    CHECK(r.ok && r.codes.empty() && has(r, "cultures: [\"en-US\", \"ja-JP\"]") && has(r, "name: loc(\"ProductName\")") && has(r, "license: \"macos/English/l.txt\"") && has(r, "readme: \"macos/r.txt\""));
    CHECK(readBytes(file("other/strings/ja-JP.json")).find("\"ProductName\": \"\xE3\x82\xA2\xE3\x83\x97\"") != std::string::npos);
    CHECK(r.says("the language xx") && r.says("the language en, which is en-US as English is") && !r.says("language fr") && r.says("left out: macos.pkg.welcome"));

    // The strings files.
    using Strings = std::map<std::string, std::string>;
    CHECK((pkg::readAnyStringsFile("\xEF\xBB\xBF// c\n\"a\\\"\" = \"b\\n\\U00e9\\\\\";\nk=v ; \"alone\";/* e */") == Strings{{"a\"", "b\n\xC3\xA9\\"}, {"k", "v"}, {"alone", "alone"}}));
    CHECK(pkg::readAnyStringsFile("").empty());
    CHECK((pkg::readAnyStringsFile(std::string("\0a\0=\0\"\xD8\x3D\xDE\x00\0\"\0;", 14)) == Strings{{"a", "\xF0\x9F\x98\x80"}}));  // UTF-16 without a mark
    // Half of a surrogate pair, in UTF-16 and escaped.
    CHECK((pkg::readAnyStringsFile(std::string("\0a\0=\0\"\xD8\x3D\0\"\0;", 12)) == Strings{{"a", "\xEF\xBF\xBD"}}));
    CHECK((pkg::readAnyStringsFile("a = \"\\Ude00\";") == Strings{{"a", "\xEF\xBF\xBD"}}));
    for (auto* bad : {"\"a\"", "\"a\" = ", "\"a\" = \"b", "\"a\" = \"b\"", "/* c", "= b;", "\"\\", "\"\\U\";", "bplist00", "<?xml"}) CHECK_REFUSED("Localizable.strings is", pkg::readAnyStringsFile(bad));
    CHECK(pkg::installRoot("") == "/" && pkg::installRoot("//Library/./Unit/") == "/Library/Unit");
    CHECK_REFUSED("a bad install-location", pkg::installRoot("a/.."));

    // Packages that are elsewhere, or have no files.
    const std::string elsewhere = R"(<choices-outline><line choice="x"/><line choice="web"/></choices-outline><pkg-ref id="x">#x.pkg</pkg-ref><pkg-ref id="web">https://example.com/web.pkg</pkg-ref>)" + choice("web", "", {"web"});
    r = import(otherPackage("part.pkg", elsewhere + choice("x", "", {"x"}), {x}), "other");
    CHECK(r.ok && r.codes == "KOMPOU8013 " && r.message.find("web (https://example.com/web.pkg)") != std::string::npos);
    CHECK_IMPORT_REFUSED("KOMPOU8005", "installs no files", otherPackage("web.pkg", elsewhere, {}));
    CHECK_IMPORT_REFUSED("KOMPOU8005", "installs no files", otherPackage("scripts.pkg", "", {{"", "", {}, {{"./postinstall", sh}}}}));
    CHECK_IMPORT_REFUSED("KOMPOU8005", "installs no files", otherPackage("empty.pkg", "", {{"", "", {{".", "", kFolder}}, {}}}));
    CHECK_IMPORT_REFUSED("KOMPOU8005", "installs no files", otherPackage("device.pkg", "", {{"", "", {{u.substr(0, 2) + "null", "", 0020644}}, {}}}));

    // An uninstaller is not looked for, and one that is given is not used. A disk image with such a package.
    write("Uninstall alone.pkg", "not Kompou's");
    CHECK(import(file("alone.pkg"), "other").codes.empty());
    r = import(file("alone.pkg"), "other", false, [&](auto& o) { o.uninstallerPath = file("Uninstall alone.pkg"); });
    CHECK(r.ok && r.codes == "KOMPOU8007 ");
    r = import(diskImage("other.dmg", {{"Alone.pkg", false, 0644, file("alone.pkg"), ""}}), "other");
    CHECK(r.ok && r.codes.empty() && r.report.diskImage && has(r, "name: \"Alone\"") && has(r, "uninstaller: false"));
    // Names of the package do not go on as code after a comment.
    r = import(otherPackage("comment2.pkg", "", {{"", "", {{u + "a", "a"}}, {}}}, {}, "x&#10;throw 1; //"), "other");
    CHECK(r.ok && has(r, "(x throw 1; //)"));
}

// ------------------------------------------------------------------ kompou diff

/// The differences of two packages, or the codes of the errors.
std::string diff(const std::string& a, const std::string& b) {
    pkg::PackageDiff r;
    Diagnostics d;
    if (pkg::diffPackages(a, b, r, d)) {
        CHECK((r.changes == 0) == (r.text == "no differences\n"));
        return r.text;
    }
    std::string codes;
    for (auto& i : d.items) codes += i.code + " " + i.where + "\n";
    return codes;
}

#define CHECK_DIFF(expected, ...)                                                                                              \
    do {                                                                                                                       \
        const std::string got = diff(__VA_ARGS__);                                                                             \
        ++g_checks;                                                                                                            \
        if (got != (expected)) {                                                                                               \
            ++g_failures;                                                                                                      \
            std::fprintf(stderr, "%s(%d): got\n%s", __FILE__, __LINE__, got.c_str());                                          \
        }                                                                                                                      \
    } while (0)

void testDiff() {
    auto scripts = [](const std::vector<Item>& items) {
        std::string s;
        pkg::CpioWriter cpio([&](const char* p, size_t n) { s.append(p, n); });
        for (auto& i : items) cpio.file(i.path, i.mode, 0, 0, 0, i.data);
        cpio.finish();
        return archived("Main.pkg/Scripts", gzipCompress(s));
    };
    const std::vector<Item> items{{"./a", "one"}, {"./b", "one"}, {"./c", "one"}, {"./l", "a", kLink}, {"./x", ""}};
    const auto a = unitPackage("a.pkg", items, simpleDistribution(),
                               {archived("Resources/t.txt", "1\n2\n3\n4\n"), archived("Resources/p.png", std::string("\0a", 2)), archived("Resources/gone", ""),
                                archived("note", "x"), scripts({{"./postinstall", "#!/bin/sh\ntrue\n", 0100755}})});
    CHECK_DIFF("no differences\n", a, a);
    // Every kind of difference, in the order of the archive.
    const auto b = unitPackage("b.pkg", {{"./a", "two"}, {"./b", "longer"}, {"./c", "one", 0100755}, {"./l", "b", kLink}, {"./x", "a", kLink}, {"./y", "."}},
                               simpleDistribution("<options customize=\"never\"/>"),
                               {archived("Resources/t.txt", "1\n3\nx\n4\n"), archived("Resources/p.png", std::string("\0b", 2)), archived("Resources/new", "12"),
                                archived("note", "y"), scripts({{"./postinstall", "#!/bin/sh\nfalse\n", 0100755}, {"./preinstall", "", 0100755}})});
    CHECK_DIFF(R"(Distribution
  +   <options customize="never"/>
Resources/gone
  - removed, 0 bytes
Resources/new
  + added, 2 bytes
Resources/p.png
  ~ content
Resources/t.txt
  - 2
  + x
Main.pkg/Payload
  ~ ./a  content
  ~ ./b  size 3 bytes -> 6 bytes
  ~ ./c  mode 0644 -> 0755
  ~ ./l  target a -> b
  ~ ./x  file 0644 0:0, 0 bytes -> link 0755 0:0 -> a
  + ./y  file 0644 0:0, 1 byte
Main.pkg/Scripts
  ~ ./postinstall  size 15 bytes -> 16 bytes
  + ./preinstall  file 0755 0:0, 0 bytes
Main.pkg/Scripts ./postinstall
  - true
  + false
other files
  ~ note
)", a, b);
    // A path that is there twice hides nothing, in either place.
    const auto once = unitPackage("once.pkg", {{"./a", "one"}});
    CHECK_DIFF("Main.pkg/Payload\n  + ./a (number 2 with this path)  file 0644 0:0, 3 bytes\n", once, unitPackage("twice.pkg", {{"./a", "one"}, {"./a", "two"}}));
    CHECK_DIFF("Main.pkg/Payload\n  ~ ./a  content\n  + ./a (number 2 with this path)  file 0644 0:0, 3 bytes\n", once,
               unitPackage("twice.pkg", {{"./a", "two"}, {"./a", "one"}}));
    // A path is as the archive has it, and what a terminal would act on is not printed.
    CHECK_DIFF("Main.pkg/Payload\n  - ./a  file 0644 0:0, 3 bytes\n  + a  file 0644 0:0, 3 bytes\n", once, unitPackage("dot.pkg", {{"a", "one"}}));
    CHECK_DIFF("Main.pkg/Payload\n  + ./\\u001b[2J\\u000a  link 0755 0:0 -> \\u0007\n", once, unitPackage("esc.pkg", {{"./a", "one"}, {"./\x1b[2J\n", "\x07", kLink}}));
    CHECK_DIFF("Resources/t\n  - a\n  + a\\u000d\n", unitPackage("lf.pkg", {}, simpleDistribution(), {archived("Resources/t", "a\n")}),
               unitPackage("crlf.pkg", {}, simpleDistribution(), {archived("Resources/t", "a\r\n")}));
    // XML that says the same, and what is no XML.
    const std::string same = "Distribution\n  ~ the same elements, written in another way (white space, comments, the order of attributes)\n";
    CHECK_DIFF(same, once, unitPackage("comment.pkg", {{"./a", "one"}}, simpleDistribution("<!-- c -->")));
    CHECK_DIFF("Distribution\n  - a\n  + b\n", unitPackage("a1.pkg", {}, "a"), unitPackage("b1.pkg", {}, "b"));
    // Another component package; the kind of the archive.
    CHECK_DIFF("Distribution\n  -   <pkg-ref id=\"com.example.unit.main\">#Main.pkg</pkg-ref>\n  +   <pkg-ref id=\"com.example.unit.main\">#Other.pkg</pkg-ref>\n"
               "Main.pkg and Other.pkg\n  ~ the same package in another folder\n",
               once, unitPackage("other.pkg", {{"./a", "one"}}, simpleDistribution({}, {}, "Other.pkg"), {}, "Other.pkg"));
    pkg::writeXar({archived("PackageInfo", kompouInfo())}, file("component.pkg"), 0);
    CHECK_DIFF("archive\n  ~ product archive -> component package\nMain.pkg and the component package\n  ~ the same package in another folder\n"
               "Main.pkg/Payload\n  - removed\n  - ./a  file 0644 0:0, 3 bytes\n", once, file("component.pkg"));
    // Two packages with one identifier are not told apart; without one, a package is only itself.
    auto withInfo = [&](const std::string& name, const std::string& info, const std::vector<std::string>& folders, const std::string& path) {
        std::string payload;
        pkg::CpioWriter cpio([&](const char* p, size_t n) { payload.append(p, n); });
        cpio.file(path, 0100644, 0, 0, 0, "one");
        cpio.finish();
        std::vector<pkg::XarFile> files{archived("Distribution", "<a/>")};
        for (auto& f : folders) files.push_back(archived(f + "/PackageInfo", info)), files.push_back(archived(f + "/Payload", payload));
        pkg::writeXar(files, file(name), 0);
        return file(name);
    };
    const std::string apart = "a.pkg\n  - removed, 1 item in its Payload\nb.pkg\n  + added, 1 item in its Payload\n";
    CHECK_DIFF(apart, withInfo("a3.pkg", "<pkg-info/>", {"a.pkg"}, "./a"), withInfo("b3.pkg", "<pkg-info/>", {"b.pkg"}, "./a"));
    CHECK_DIFF(apart + "c.pkg\n  + added, 1 item in its Payload\n", withInfo("a4.pkg", kompouInfo(), {"a.pkg"}, "./a"),
               withInfo("b4.pkg", kompouInfo(), {"b.pkg", "c.pkg"}, "./a"));
    // The same file below another install-location, and a location that is none.
    auto at = [](const std::string& location) { return "<pkg-info identifier=\"x\" install-location=\"" + location + "\"/>"; };
    const auto below = withInfo("below.pkg", at("/Library/"), {"a.pkg"}, "./a"), top = withInfo("top.pkg", at("/"), {"a.pkg"}, "./Library/a");
    const std::string info = "a.pkg/PackageInfo\n  - <pkg-info identifier=\"x\" install-location=\"/Library/\"/>\n  + <pkg-info identifier=\"x\" install-location=\"";
    CHECK_DIFF(info + "/\"/>\n", below, top);
    CHECK_DIFF(info + "/\"/>\na.pkg/Payload, by the paths on the Mac\n  - ./Library/a  file 0644 0:0, 3 bytes\n  + ./b  file 0644 0:0, 3 bytes\n", below,
               withInfo("b5.pkg", at("/"), {"a.pkg"}, "./b"));
    CHECK_DIFF(info + "/../\"/>\n", below, withInfo("bad5.pkg", at("/../"), {"a.pkg"}, "./a"));
    CHECK_DIFF("Resources/t\n  + a\n", unitPackage("empty.pkg", {}, simpleDistribution(), {archived("Resources/t", "")}),
               unitPackage("a2.pkg", {}, simpleDistribution(), {archived("Resources/t", "a")}));
    // Texts of any length end soon: too many lines to compare, or too long to be compared as text.
    std::string many, others;
    for (int i = 0; i < 3000; ++i) many += "a" + std::to_string(i) + "\n", others += "b" + std::to_string(i) + "\n";
    auto withText = [&](const std::string& name, const std::string& text) { return unitPackage(name, {}, simpleDistribution(), {archived("Resources/t", text)}); };
    CHECK_DIFF("Resources/t\n  ~ 3001 lines -> 3001 lines, too many to compare one by one\n", withText("many.pkg", many), withText("others.pkg", others));
    CHECK_DIFF("Resources/t\n  ~ size 2000000 bytes -> 1 byte\n", withText("long.pkg", std::string(2000000, 'a')), withText("short.pkg", "a"));
    // Files that cannot be read, each named; a Payload that takes far more than the package.
    CHECK_DIFF("KOMPOU6020 " + write("bad.pkg", "xar!") + "\nKOMPOU6020 " + file("none.pkg") + "\n", file("bad.pkg"), file("none.pkg"));
    std::string payload;
    pkg::CpioWriter cpio([&](const char* p, size_t n) { payload.append(p, n); });
    cpio.file("./a", 0100644, 0, 0, 0, "");
    cpio.finish();
    CHECK(readCpio(payload + std::string(10000, '\0'), 4096).entries.size() == 1);
    CHECK_REFUSED("data after the end", readCpio(payload + std::string(2000000, '\0'), 4096));
    payload.replace(65, 11, "77777777777");  // the size of ./a: 8 GB
    pkg::writeXar({archived("PackageInfo", kompouInfo()), archived("Payload", payload)}, file("large.pkg"), 0);
    pkg::PackageDiff r;
    Diagnostics d;
    CHECK(!pkg::diffPackages(file("large.pkg"), once, r, d) && d.items.size() == 1 && d.items[0].message.find("more than 1 GB") != std::string::npos);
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
        {"disk image", testDiskImage}, {"udif", testUdif}, {"ds_store", testDsStore}, {"damaged files", testDamaged},
        {"languages", testLanguages}, {"import", testImport}, {"other tools", testOtherTools}, {"diff", testDiff}};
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
