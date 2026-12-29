// Unit tests for the middle layer: GUIDs, short names, sequences, definition
// parsing and lowering. A tiny self-contained harness keeps the dependency list
// at choc + QuickJS.
#include "core/Json.h"
#include "core/Paths.h"
#include "core/Process.h"
#include "core/Text.h"
#include "core/TsText.h"
#include "core/Uuid.h"
#include "frontend/Frontend.h"
#include "ir/FromJson.h"
#include "ir/Localization.h"
#include "js/QuickJS.h"
#include "linuxpkg/Check.h"
#include "linuxpkg/Folders.h"
#include "msi/Cabinet.h"
#include "msi/Compare.h"
#include "msi/Import.h"
#include "msi/Inspect.h"
#include "msi/Lower.h"
#include "msi/PeMeaning.h"
#include "msi/Sequences.h"
#include "msi/ShortNames.h"
#include "msi/Writer.h"
#include "pkg/Check.h"
#include "pkg/Folders.h"
#include "pkg/Identifiers.h"
#include "practice/Generate.h"
#include "practice/Practices.h"
#include "project/NewProject.h"
#if KOMPOU_MACOS_TARGETS || KOMPOU_LINUX_TARGETS
#include "core/Compress.h"
#include "core/Sha1.h"
#endif
#if KOMPOU_LINUX_TARGETS
#include "linuxpkg/Deb.h"
#include "linuxpkg/Elf.h"
#include "linuxpkg/Lower.h"
#include "linuxpkg/Rpm.h"
#include "linuxpkg/Scripts.h"
#include "linuxpkg/Tar.h"
#include "sign/Sha256.h"
#endif
#if KOMPOU_MACOS_TARGETS
#include "dmg/DsStore.h"
#include "dmg/Hfs.h"
#include "dmg/Udif.h"
#include "pkg/Bom.h"
#include "pkg/Build.h"
#include "pkg/Cpio.h"
#include "pkg/Distribution.h"
#include "pkg/Languages.h"
#include "pkg/Lower.h"
#include "pkg/Names.h"
#include "pkg/Uninstaller.h"
#include "pkg/Xar.h"
#endif

#include <choc/text/choc_JSON.h>

#include <cstdio>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <functional>
#include <iterator>
#include <map>
#include <memory>
#include <set>
#include <string>
#include <vector>

namespace {

int g_failures = 0;
int g_checks = 0;

#define CHECK(cond)                                                                \
    do {                                                                           \
        ++g_checks;                                                                \
        if (!(cond)) {                                                             \
            ++g_failures;                                                          \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                          \
    } while (0)

#define CHECK_EQ(a, b)                                                             \
    do {                                                                           \
        ++g_checks;                                                                \
        auto va = (a);                                                             \
        auto vb = (b);                                                             \
        if (!(va == vb)) {                                                         \
            ++g_failures;                                                          \
            std::fprintf(stderr, "%s(%d): CHECK_EQ failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                          \
    } while (0)

struct TestCase {
    const char* name;
    std::function<void()> fn;
};
std::vector<TestCase>& registry() {
    static std::vector<TestCase> r;
    return r;
}
struct Register {
    Register(const char* n, std::function<void()> f) { registry().push_back({n, std::move(f)}); }
};
#define TEST(name)                                     \
    void test_##name();                                \
    Register reg_##name(#name, test_##name);           \
    void test_##name()

using namespace kompou;

// ---------------------------------------------------------------------------
// GUIDs

TEST(uuid_v5_matches_rfc_vector) {
    // RFC 9562 namespace DNS (6ba7b810-9dad-11d1-80b4-00c04fd430c8), name "python.org"
    // -> 886313e1-3b8a-5372-9b90-0c9aee199e5d (well-known reference value).
    auto dns = parseGuid("6ba7b810-9dad-11d1-80b4-00c04fd430c8");
    CHECK(dns.has_value());
    CHECK_EQ(formatGuid(uuidV5(*dns, "python.org")), std::string("{886313E1-3B8A-5372-9B90-0C9AEE199E5D}"));
}

// ---------------------------------------------------------------------------
// The QuickJS context (src/js/QuickJS.cpp)

// An exception from a host function is a JavaScript Error. In a build with asserts, the destruction of the context
// also checks that no JavaScript object is left (JS_FreeRuntime).
TEST(js_host_function_exceptions) {
    const std::string message = "not found: " + std::string(300, 'x') + " \xE6\x97\xA5\xE6\x9C\xAC";
    auto run = [&](const std::string& code, std::string& error) {
        auto ctx = js::createContext();
        ctx.registerFunction("fail", [&](choc::javascript::ArgumentList) -> choc::value::Value {
            throw choc::javascript::Error(message);
        });
        ctx.registerFunction("echo", [](choc::javascript::ArgumentList args) -> choc::value::Value {
            return choc::value::createString(args.get<std::string>(0));
        });
        try {
            auto result = ctx.evaluateExpression(code);
            return result.isString() ? std::string(result.getString()) : std::string();
        } catch (const choc::javascript::Error& e) {
            error = e.what();
            return std::string();
        }
    };
    std::string error;
    // Not caught by the script: evaluateExpression() throws it, with the stack after the message.
    CHECK_EQ(run("(function outer() { const held = { a: [1, 2] }; fail(held, 'text'); return 'no'; })()", error), std::string());
    CHECK_EQ(error.substr(0, message.size() + 1), message + "\n");
    CHECK(error.find("outer") != std::string::npos);
    // Caught by the script.
    error.clear();
    CHECK_EQ(run("(function () { try { fail({}); } catch (e) { return String(e instanceof Error) + e.message; } })()", error),
             "true" + message);
    CHECK_EQ(error, std::string());
    // Thrown while an argument is converted.
    CHECK_EQ(run("(function () { const o = { get a() { throw new Error('getter'); } };"
                 " try { echo(o); } catch (e) { return e.message.split('\\n')[0]; } })()", error),
             std::string("getter"));
    CHECK_EQ(error, std::string());
    CHECK_EQ(run("echo('text')", error), std::string("text"));
}

// ---------------------------------------------------------------------------
// The meaning of a PE image in a stream (msi/PeMeaning), which the cross test compares: the same for two layouts of
// the same resources (as UpdateResourceW and porting's Pe.cpp write them), different when the content differs.

namespace pe_test {

void put16(std::string& b, size_t at, uint32_t v) { b[at] = char(v); b[at + 1] = char(v >> 8); }
void put32(std::string& b, size_t at, uint32_t v) { put16(b, at, v); put16(b, at + 2, v >> 16); }

struct Layout {
    uint32_t align = 8;           // of the resource data
    const char* fill = "";        // what fills the gaps ("" = zeros, else repeated)
    uint16_t majorVersion = 0;    // of every resource directory
    uint32_t codePage = 0;        // of every resource entry
    uint32_t initializedData = 0x400;
};

// A PE32+ DLL: .text (code), .rsrc with RT_RCDATA "ALPHA" and RT_RCDATA 7 (language 0x409), .reloc after them.
std::string image(const Layout& l, const std::string& alpha = "x", char code = '\xC3') {
    std::string b(0x800, '\0');
    b[0] = 'M'; b[1] = 'Z';
    put32(b, 0x3c, 0x40);
    b.replace(0x40, 4, std::string("PE\0\0", 4));
    put16(b, 0x44, 0x8664);        // Machine
    put16(b, 0x46, 3);             // NumberOfSections
    put16(b, 0x54, 240);           // SizeOfOptionalHeader
    put16(b, 0x56, 0x2022);
    const size_t opt = 0x58;
    put16(b, opt, 0x20b);
    put32(b, opt + 8, l.initializedData);
    put32(b, opt + 16, 0x1000);    // AddressOfEntryPoint
    put32(b, opt + 32, 0x1000);    // SectionAlignment
    put32(b, opt + 36, 0x200);     // FileAlignment
    put32(b, opt + 108, 16);       // NumberOfRvaAndSizes
    auto fillGap = [&](std::string& s, size_t from, size_t to) {
        for (size_t i = 0; *l.fill && from + i < to; ++i) s[from + i] = l.fill[i % std::strlen(l.fill)];
    };
    // .rsrc: root, one type directory, two name directories, two entries, the string, the data.
    std::string r(0x200, '\0');
    auto dir = [&](size_t at, uint16_t named, uint16_t ids) {
        put16(r, at + 8, l.majorVersion); put16(r, at + 12, named); put16(r, at + 14, ids);
    };
    dir(0, 0, 1);    put32(r, 16, 10);            put32(r, 20, 0x80000000u | 24);
    dir(24, 1, 1);   put32(r, 40, 0x80000000u | 0xA0); put32(r, 44, 0x80000000u | 56);
                     put32(r, 48, 7);             put32(r, 52, 0x80000000u | 80);
    dir(56, 0, 1);   put32(r, 72, 0x409);         put32(r, 76, 104);
    dir(80, 0, 1);   put32(r, 96, 0x409);         put32(r, 100, 120);
    put16(r, 0xA0, 5);
    for (int i = 0; i < 5; ++i) put16(r, 0xA2 + 2 * i, uint16_t("ALPHA"[i]));
    size_t data = 0xB0;
    const std::string seven = "hello";
    size_t entry = 104;
    for (auto& d : {alpha, seven}) {
        put32(r, entry, 0x2000 + uint32_t(data)); put32(r, entry + 4, uint32_t(d.size())); put32(r, entry + 8, l.codePage);
        r.replace(data, d.size(), d);
        size_t next = (data + d.size() + l.align - 1) / l.align * l.align;
        fillGap(r, data + d.size(), next);
        data = next; entry += 16;
    }
    fillGap(r, data, r.size());
    put32(b, opt + 112 + 2 * 8, 0x2000); put32(b, opt + 112 + 2 * 8 + 4, uint32_t(data));   // resources
    put32(b, opt + 112 + 5 * 8, 0x3000); put32(b, opt + 112 + 5 * 8 + 4, 8);                // base relocations
    struct S { const char* name; uint32_t vsize, va, ptr, ch; };
    const S sections[] = {{".text", 1, 0x1000, 0x200, 0x60000020}, {".rsrc", uint32_t(data), 0x2000, 0x400, 0x40000040},
                          {".reloc", 8, 0x3000, 0x600, 0x42000040}};
    for (int i = 0; i < 3; ++i) {
        size_t at = opt + 240 + 40 * i;
        b.replace(at, std::strlen(sections[i].name), sections[i].name);
        put32(b, at + 8, sections[i].vsize); put32(b, at + 12, sections[i].va);
        put32(b, at + 16, 0x200); put32(b, at + 20, sections[i].ptr); put32(b, at + 36, sections[i].ch);
    }
    b[0x200] = code;
    b.replace(0x400, r.size(), r);
    b.replace(0x600, 8, std::string("\0\x10\0\0\x08\0\0\0", 8));
    return b;
}

} // namespace pe_test

TEST(pe_meaning_ignores_the_resource_layout) {
    using pe_test::image;
    pe_test::Layout porting;   // 8-byte alignment, zeros, MajorVersion 0, code page 0
    pe_test::Layout windows{4, "PADDINGXXPADDING", 4, 1252, 0x600};
    std::string a = image(porting), b = image(windows);
    CHECK(a != b);
    std::string ma = msi::peMeaningJson(a), mb = msi::peMeaningJson(b);
    CHECK(!ma.empty());
    CHECK_EQ(ma, mb);
    CHECK(ma.find("{\"type\": 10, \"name\": \"ALPHA\", \"language\": 1033, \"bytes\": 1, ") != std::string::npos);
    CHECK(ma.find("{\"type\": 10, \"name\": 7, \"language\": 1033, \"bytes\": 5, ") != std::string::npos);
    CHECK(ma.find("\"entry\": {\"section\": \".text\", \"offset\": 0}") != std::string::npos);
    CHECK(ma.find("{\"index\": 5, \"section\": \".reloc\", \"offset\": 0, \"size\": 8}") != std::string::npos);
    CHECK(ma.find("\".rsrc\"") == std::string::npos);
    // The content counts: a resource, or the code.
    CHECK(msi::peMeaningJson(image(windows, "y")) != mb);
    CHECK(msi::peMeaningJson(image(windows, "x", '\x90')) != mb);
    // Not a PE: no meaning (the stream is compared by its bytes).
    CHECK_EQ(msi::peMeaningJson("MZ"), std::string());
    CHECK_EQ(msi::peMeaningJson(std::string(0x100, 'x')), std::string());
    std::string cut = a.substr(0, 0x500);
    CHECK_EQ(msi::peMeaningJson(cut), std::string());
}

// Every entry of the types leads to one directory of names, and every entry of that to one of languages: `n` entries in each
// give n * n * n resources, all with the same `size` bytes.
TEST(pe_meaning_of_a_resource_tree_that_shares_its_directories) {
    auto shared = [](uint32_t n, uint32_t size) {
        using pe_test::put32;
        const uint32_t dir = 16 + 8 * n, data = 3 * dir + 16;
        std::string r(data + size, '\0');
        for (uint32_t level = 0; level < 3; ++level) {
            r[level * dir + 14] = char(n);
            for (uint32_t i = 0; i < n; ++i) {
                put32(r, level * dir + 16 + 8 * i, i + 1);
                put32(r, level * dir + 20 + 8 * i, level < 2 ? 0x80000000u + (level + 1) * dir : 3 * dir);
            }
        }
        put32(r, 3 * dir, 0x2000 + data);
        put32(r, 3 * dir + 4, size);
        std::string b = pe_test::image({});
        const size_t opt = 0x58, section = opt + 240 + 40;  // .rsrc
        put32(b, opt + 112 + 2 * 8 + 4, uint32_t(r.size()));
        for (size_t at : {section + 8, section + 16}) put32(b, at, uint32_t(r.size()));
        put32(b, section + 20, uint32_t(b.size()));
        return b + r;
    };
    CHECK(msi::peMeaningJson(shared(2, 16)).find("\"type\": 2, \"name\": 2, \"language\": 2, \"bytes\": 16") != std::string::npos);
    CHECK_EQ(msi::peMeaningJson(shared(30, 4096)), std::string());  // 100 MB to hash
    CHECK_EQ(msi::peMeaningJson(shared(100, 0)), std::string());    // a million resources
}

#if KOMPOU_MACOS_TARGETS || KOMPOU_LINUX_TARGETS
// ---------------------------------------------------------------------------
// SHA-1 (core/Sha1, the checksums of the macOS package formats and of the header of an .rpm). With one of these targets
// only, as the writers below.

TEST(sha1_matches_fips_vectors) {
    CHECK_EQ(sha1Hex(""), std::string("da39a3ee5e6b4b0d3255bfef95601890afd80709"));
    CHECK_EQ(sha1Hex("abc"), std::string("a9993e364706816aba3e25717850c26c9cd0d89d"));
    CHECK_EQ(sha1Hex("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq"),
             std::string("84983e441c3bd26ebaae4aa1f95129e5e54670f1"));
    CHECK_EQ(sha1Hex(std::string(1000000, 'a')), std::string("34aa973cd4c4daa4f61eeb2bdbad27316534016f"));
    CHECK_EQ(sha1Digest("abc").size(), size_t(20));
    CHECK_EQ(uint8_t(sha1Digest("abc")[0]), uint8_t(0xa9));
}

TEST(sha1_in_pieces_equals_at_once) {
    std::string data;
    for (int i = 0; i < 1000; ++i) data += char(i * 7 + 3);
    for (size_t step : {size_t(1), size_t(55), size_t(56), size_t(63), size_t(64), size_t(65), size_t(999)}) {
        Sha1 h;
        for (size_t at = 0; at < data.size(); at += step) h.update(data.substr(at, step));
        CHECK_EQ(h.hex(), sha1Hex(data));
    }
    // The same digest as Windows CNG (core/Uuid.h), which the GUIDs use.
    auto cng = sha1(data);
    CHECK_EQ(sha1Digest(data), std::string(reinterpret_cast<const char*>(cng.data()), cng.size()));
}

// ---------------------------------------------------------------------------
// Deflate and CRC-32 (core/Compress, miniz)

TEST(crc32_check_value) {
    CHECK_EQ(crc32(std::string("123456789")), uint32_t(0xCBF43926));
    CHECK_EQ(crc32(std::string()), uint32_t(0));
    CHECK_EQ(crc32(std::string("6789"), crc32(std::string("12345"))), uint32_t(0xCBF43926));
}

TEST(zlib_and_gzip_round_trip) {
    std::string text;
    for (int i = 0; i < 5000; ++i) text += "kompou " + std::to_string(i % 97) + "\n";
    for (const std::string& data : {std::string(), std::string("a"), text}) {
        auto z = zlibCompress(data);
        CHECK(z.size() >= 2 && uint8_t(z[0]) == 0x78);
        CHECK(zlibDecompress(z) == std::optional<std::string>(data));
        auto g = gzipCompress(data);
        CHECK(gzipDecompress(g) == std::optional<std::string>(data));
    }
    CHECK(zlibCompress(text).size() < text.size() / 10);
    // The same input gives the same bytes; the gzip header has no time (MTIME 0) and OS 3.
    CHECK_EQ(gzipCompress(text), gzipCompress(text));
    auto g = gzipCompress(text);
    CHECK_EQ(g.substr(0, 8), std::string("\x1f\x8b\x08\x00\x00\x00\x00\x00", 8));
    CHECK_EQ(uint8_t(g[9]), uint8_t(3));
    // A damaged stream is refused.
    auto bad = g;
    bad[bad.size() - 6] ^= 1;  // the CRC-32
    CHECK(!gzipDecompress(bad));
    CHECK(!zlibDecompress(zlibCompress(text).substr(0, 20)));
}
#endif

TEST(new_project_has_a_folder_of_its_own) {
    namespace fs = std::filesystem;
    auto work = fs::temp_directory_path() / ("kompou-unit-" + formatGuid(uuidV4()));
    fs::create_directories(work / "empty");
    fs::create_directories(work / "used");
    std::ofstream(work / "used" / "mine.txt") << "mine";
    std::ofstream(work / "file") << "mine";
    auto names = [](const fs::path& dir) {
        std::set<std::string> out;
        for (const auto& e : fs::directory_iterator(dir)) out.insert(e.path().filename().u8string());
        return out;
    };
    const auto before = names(work);
    const std::string location = work.u8string();

    // Refused, and nothing written.
    for (const char* name : {"", ".", "..", "a/b", "a\\b", "../up", "C:", "a?", "a\tb", "end.", "end ", "con", "NUL.txt", "used", "file"}) {
        auto r = project::createProject(location, name, "x");
        CHECK(r.installer.empty());
        CHECK_EQ(r.errors.size(), size_t(1));
    }
    CHECK_EQ(project::createProject("", "", "x").errors.size(), size_t(2));
    CHECK_EQ(project::createProject("relative", "app", "x").errors.size(), size_t(1));
    CHECK(names(work) == before);
    CHECK(names(work / "used") == std::set<std::string>{"mine.txt"});

    // Made in its own folder, also in a location that is not there yet and in a folder that is empty.
    const std::set<std::string> files = {"installer.ts", "msi.d.ts", "tsconfig.json"};
    auto r = project::createProject((work / "new").u8string(), "\xE8\xA3\xBD\xE5\x93\x81 1.0", "x");  // 製品 1.0
    CHECK(r.errors.empty());
    CHECK(names(work / "new").size() == 1);
    CHECK(fs::is_regular_file(fs::u8path(r.installer)));
    CHECK(names(fs::u8path(r.installer).parent_path()) == files);
    r = project::createProject(location, "empty", "x", project::kExampleReadme);
    CHECK_EQ(r.installer, (work / "empty" / "installer.ts").u8string());
    CHECK_EQ(names(work / "empty").size(), files.size() + 1);
    CHECK_EQ(project::createProject(location, "empty", "x").errors.size(), size_t(1));
    std::error_code ec;
    fs::remove_all(work, ec);
}

TEST(uuid_v4_is_random_and_versioned) {
    auto a = uuidV4(), b = uuidV4();
    CHECK(a != b);
    CHECK_EQ(a[6] >> 4, 4);
    CHECK_EQ(a[8] & 0xC0, 0x80);
}

TEST(guid_parse_and_normalize) {
    CHECK_EQ(*normalizeGuid("{2fa96af0-60f3-47a9-9b86-62996ce2215b}"), std::string("{2FA96AF0-60F3-47A9-9B86-62996CE2215B}"));
    CHECK_EQ(*normalizeGuid("2FA96AF0-60F3-47A9-9B86-62996CE2215B"), std::string("{2FA96AF0-60F3-47A9-9B86-62996CE2215B}"));
    CHECK(!parseGuid("{2FA96AF0-60F3-47A9-9B86-62996CE2215}"));
    CHECK(!parseGuid("not a guid"));
    CHECK(!parseGuid("{2FA96AF0-60F3-47A9-9B86-62996CE2215BX}"));
}

// ---------------------------------------------------------------------------
// Text

TEST(identifiers) {
    CHECK(isMsiIdentifier("INSTALLFOLDER"));
    CHECK(isMsiIdentifier("_a.b1"));
    CHECK(!isMsiIdentifier("1abc"));
    CHECK(!isMsiIdentifier("a-b"));
    CHECK(!isMsiIdentifier(""));
    CHECK(isMsiIdentifier(toMsiIdentifier("my file-1.txt")));
    CHECK(isMsiIdentifier(toMsiIdentifier("1st")));
}

TEST(utf8_roundtrip) {
    std::string s = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E \xF0\x9F\x98\x80";  // 日本語 + emoji
    CHECK_EQ(narrow(widen(s)), s);
}

// ---------------------------------------------------------------------------
// JSON (src/core/Json.h)

// The definition is read by kompou::json: what it reads, writes and reports is what choc::json does.
TEST(json_agrees_with_choc) {
    auto describe = [](auto&& parseAndWrite) {
        try {
            return parseAndWrite();
        } catch (const choc::json::ParseError& e) {
            return std::to_string(e.lineAndColumn.line) + ":" + std::to_string(e.lineAndColumn.column) + " " + e.what();
        } catch (const std::exception& e) {
            return std::string("error: ") + e.what();
        }
    };
    std::string large = "{";  // enough names for the index of names
    for (int i = 0; i < 40; ++i) large += (i ? ",\"k" : "\"k") + std::to_string(i) + "\": " + std::to_string(i);
    const std::string texts[] = {
        "", " ", "5", "{}", "[]", "[[], {}, [[]]]", "{} ignored", "{ \"a\": [1, -2, 0.1, 1e5, 1e-7, -0, -0.0, null, true, false] }",
        "[9223372036854775807, 9223372036854775808, 1e400]", R"(["\u00e9\ud83d\ude00 \" \\ \/ \n\t\b\f\r\a \x"])", "[\"\xE6\x97\xA5\x01\"]",
        "{\n  \"a\": { \"b\": [] },\n  \"c\": \"\"\n}", large + "}",
        // Errors
        "{", "[", "[1", "[1,]", "[1 2]", "{ \"a\" 1 }", "{ a: 1 }", "{ \"\": 1 }", "{\n \"a\": nul }", "[1.5.2]", "[1e+5]", "[-]", "[\"a", "[\"\\",
        "[\"\\u12g4\"]", "[\"\\ud800\"]", "[\"\\ud800\\u0041\"]", "[\"\\u0000\"]", "[\"\xFF\"]", "{ \"a\": 1, \"a\": 2 }",
        "{ \"a\": 1, \"a\": }", large + ", \"k7\": 1}", large + ", \"k40\": 1, \"k40\": 1}"};
    for (auto& text : texts)
        for (bool lines : {false, true})
            CHECK_EQ(describe([&] { return json::toString(json::parse(text), lines); }),
                     describe([&] { return choc::json::toString(choc::json::parse(text), lines); }));
}

// ---------------------------------------------------------------------------
// Short names

TEST(short_names_valid) {
    CHECK(msi::isValidShortName("README.TXT"));
    CHECK(msi::isValidShortName("a"));
    CHECK(!msi::isValidShortName("toolongname.txt"));
    CHECK(!msi::isValidShortName("a.text"));
    CHECK(!msi::isValidShortName("a b.txt"));
    CHECK(!msi::isValidShortName("a+b.txt"));
    CHECK(msi::isValidLongName("My App.exe"));
    CHECK(!msi::isValidLongName("a:b"));
    CHECK(!msi::isValidLongName(""));
}

TEST(short_names_unique_per_scope) {
    msi::ShortNameScope scope;
    CHECK_EQ(scope.makeFilename("app.exe"), std::string("app.exe"));
    auto a = scope.makeFilename("Long Name One.txt");
    auto b = scope.makeFilename("Long Name Two.txt");
    CHECK(a != b);
    CHECK(a.find('|') != std::string::npos);
    auto shortA = a.substr(0, a.find('|'));
    auto shortB = b.substr(0, b.find('|'));
    CHECK(msi::isValidShortName(shortA));
    CHECK(msi::isValidShortName(shortB));
    CHECK(!iequals(shortA, shortB));
    CHECK_EQ(a.substr(a.find('|') + 1), std::string("Long Name One.txt"));
    // A long name that is already 8.3 but taken gets a generated short name.
    auto again = scope.makeFilename("APP.EXE");
    CHECK(again.find('|') != std::string::npos);
}

TEST(short_names_take_the_first_free_number) {
    msi::ShortNameScope scope;
    auto shortOf = [&](const std::string& name) {
        auto s = scope.makeFilename(name);
        return s.substr(0, s.find('|'));
    };
    CHECK_EQ(shortOf("picture 1.jpeg"), std::string("PICTUR~1.JPE"));
    scope.makeFilename("cover.jpeg", "pictur~3.jpe");  // given in the definition
    CHECK_EQ(shortOf("picture 2.jpeg"), std::string("PICTUR~2.JPE"));
    CHECK_EQ(shortOf("picture 3.jpeg"), std::string("PICTUR~4.JPE"));
    CHECK_EQ(shortOf("picture 3.text"), std::string("PICTUR~1.TEX"));
    for (int i = 5; i < 10; ++i) shortOf("picture.jpeg");
    // Two digits leave one character less for the name, which other names can share.
    CHECK_EQ(shortOf("pictu.jpeg"), std::string("PICTU~1.JPE"));
    CHECK_EQ(shortOf("picture.jpeg"), std::string("PICTU~10.JPE"));
}

TEST(short_names_preview_does_not_reserve) {
    // `kompou import` asks what Kompou would generate before it decides on an explicit shortName.
    msi::ShortNameScope scope;
    CHECK_EQ(scope.preview("readme.txt"), std::string("readme.txt"));
    CHECK_EQ(scope.preview("readme.txt"), std::string("readme.txt"));
    auto p = scope.preview("Long Name.txt");
    CHECK_EQ(scope.makeFilename("Long Name.txt"), p);
    CHECK(scope.preview("Long Name.txt") != p);  // the first short name is taken now
    CHECK_EQ(scope.preview("Long Name.txt"), scope.makeFilename("Long Name.txt"));
    scope.makeFilename("readme.txt");
    CHECK(scope.preview("README.TXT").find('|') != std::string::npos);
}

// ---------------------------------------------------------------------------
// Sequences

TEST(sequence_relative_placement) {
    msi::SequenceTable t("InstallExecuteSequence");
    t.addFixed("InstallFiles", 4000);
    t.addFixed("CreateShortcuts", 4500);
    int a = t.addAfter("A", "InstallFiles", "", "test");
    int b = t.addAfter("B", "A", "", "test");
    int c = t.addBefore("C", "CreateShortcuts", "", "test");
    CHECK(4000 < a && a < b && b < c && c < 4500);
    // A second action "after InstallFiles" goes after the chain already placed there.
    int d = t.addAfter("D", "InstallFiles", "", "test");
    CHECK(d > a);
    auto items = t.items();
    for (size_t i = 1; i < items.size(); ++i) CHECK(items[i - 1].sequence < items[i].sequence);
}

TEST(sequence_missing_anchor_throws) {
    msi::SequenceTable t("InstallExecuteSequence");
    t.addFixed("InstallFiles", 4000);
    bool threw = false;
    try {
        t.addAfter("A", "NoSuchAction", "", "test");
    } catch (const FatalError& e) {
        threw = true;
        CHECK(!e.diag.fix.empty());
    }
    CHECK(threw);
}

TEST(standard_sequences_admin_has_install_files) {
    msi::StandardActionNeeds needs;  // no files at all
    auto seqs = msi::standardSequences(needs);
    bool found = false;
    for (auto& s : seqs)
        if (s.name() == "AdminExecuteSequence") found = s.has("InstallFiles");  // ICE26
    CHECK(found);
}

// ---------------------------------------------------------------------------
// Definition parsing and lowering

std::string fixtures() { return KOMPOU_TEST_FIXTURES; }

std::string definition(const std::string& version, const std::string& extra = {}) {
    return R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": ")" + version + R"(",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "INSTALLFOLDER": { "parent": "ProgramFiles64Folder", "name": "Unit Test" } },
      "features": { "Main": { "title": "Main" } },
      "components": {
        "App": { "directory": "INSTALLFOLDER", "feature": "Main", "file": "hello.txt" },
        "Reg": { "directory": "INSTALLFOLDER", "feature": "Main",
                 "registry": [{ "key": "Software\\Kompou tests", "name": "x", "value": "1", "keyPath": true }] }
      })" + extra + "}";
}

struct Lowered {
    bool ok = false;
    Diagnostics diags;
    msi::LowerResult result;
};

Lowered lowerJson(const std::string& json, const std::string& caHostDll = {}) {
    Lowered l;
    ir::Package pkg;
    if (!ir::packageFromJson(json, fixtures(), pkg, l.diags)) return l;
    auto work = std::filesystem::temp_directory_path() / ("kompou-unit-" + formatGuid(uuidV4()));
    std::filesystem::create_directories(work);
    msi::LowerOptions opt;
    opt.workDir = work.u8string();
    opt.caHostDll = caHostDll;
    try {
        l.ok = msi::lower(pkg, opt, l.result, l.diags);
    } catch (const FatalError& e) {
        l.diags.add(e.diag);
    }
    std::error_code ec;
    std::filesystem::remove_all(work, ec);
    return l;
}

bool hasCode(const Diagnostics& d, const std::string& code) {
    for (auto& i : d.items)
        if (i.code == code) return true;
    return false;
}

std::string cell(const msi::Database& db, const std::string& table, const std::string& key, const std::string& column) {
    auto it = db.tables.find(table);
    if (it == db.tables.end()) return "<no table>";
    const msi::Row* row = it->second.findByKey(key);
    if (!row) return "<no row>";
    auto idx = it->second.def.columnIndex(column);
    if (idx < 0) return "<no column>";
    return msi::cellToString((*row)[static_cast<size_t>(idx)]);
}

std::string property(const msi::Database& db, const std::string& name) { return cell(db, "Property", name, "Value"); }

TEST(lower_minimal_definition) {
    auto l = lowerJson(definition("1.0.0"));
    for (auto& d : l.diags.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(d).c_str());
    CHECK(l.ok);
    auto& db = l.result.db;
    CHECK_EQ(property(db, "ProductName"), std::string("Unit"));
    CHECK_EQ(property(db, "ALLUSERS"), std::string("1"));
    CHECK_EQ(cell(db, "Component", "App", "KeyPath"), std::string("App"));
    CHECK_EQ(cell(db, "Component", "Reg", "Directory_"), std::string("INSTALLFOLDER"));
    CHECK_EQ(l.result.cabEntries.size(), size_t(1));
    CHECK(db.has("Upgrade"));
}

TEST(cabinets_split_at_file_boundaries) {
    auto entries = [](std::vector<uint64_t> sizes) {
        std::vector<msi::CabEntry> v;
        for (auto s : sizes) v.push_back({"x", "x", s});
        return v;
    };
    using Counts = std::vector<size_t>;
    CHECK(msi::planCabinets(entries({}), 100, 10).empty());
    CHECK(msi::planCabinets(entries({10, 20, 30}), 100, 10) == Counts({3}));
    // 60 + 50 > 100: the second file starts a new cabinet; a file over the limit gets its own.
    CHECK(msi::planCabinets(entries({60, 50, 250, 1}), 100, 10) == Counts({1, 1, 1, 1}));
    CHECK(msi::planCabinets(entries({50, 50, 1}), 100, 10) == Counts({2, 1}));
    // File count limit.
    CHECK(msi::planCabinets(entries({1, 1, 1, 1, 1}), 100, 2) == Counts({2, 2, 1}));
    // More than 65535 files no longer fail: they are split.
    CHECK(msi::planCabinets(entries(std::vector<uint64_t>(70000, 1)), 1ull << 40, 65535) == Counts({65535, 4465}));

    CHECK_EQ(msi::cabinetName("product.cab", 1, 1), std::string("product.cab"));
    CHECK_EQ(msi::cabinetName("product.cab", 2, 3), std::string("product2.cab"));
    CHECK_EQ(msi::cabinetName("product.cab", 12, 12), std::string("produc12.cab"));
    CHECK_EQ(msi::cabinetName("data.cab", 3, 3), std::string("data3.cab"));
}

std::string firstCabinet(const msi::Database& db) {
    auto& t = db.tables.at("Media");
    return msi::cellToString(t.rows.at(0)[size_t(t.def.columnIndex("Cabinet"))]);
}

TEST(media_layouts) {
    auto media = [](const std::string& m) { return lowerJson(definition("1.0.0", R"(, "media": )" + m)); };
    // External: the Media row names a file, not a stream ('#').
    auto ext = media(R"({ "layout": "external", "cabinet": "app.cab" })");
    CHECK(ext.ok);
    CHECK_EQ(firstCabinet(ext.result.db), std::string("app.cab"));
    CHECK(!ext.result.embedCabinets);
    CHECK_EQ(ext.result.db.summary.wordCount, 2);
    // Uncompressed: no cabinet, source paths below the package (long names), Word Count bit 1 clear.
    auto loose = media(R"({ "layout": "uncompressed" })");
    CHECK(loose.ok);
    CHECK(loose.result.cabinets.empty());
    CHECK_EQ(firstCabinet(loose.result.db), std::string(""));
    CHECK_EQ(loose.result.db.summary.wordCount, 0);
    CHECK_EQ(loose.result.layoutFiles.size(), size_t(1));
    if (!loose.result.layoutFiles.empty())
        CHECK_EQ(loose.result.layoutFiles[0].relativePath, std::string("PFiles64\\Unit Test\\hello.txt"));
    auto unused = media(R"({ "layout": "uncompressed", "compression": "lzx" })");
    CHECK(unused.ok && hasCode(unused.diags, "KOMPOU1504"));
    CHECK(hasCode(media(R"({ "maxCabinetSize": 4096 })").diags, "KOMPOU1502"));
    CHECK(hasCode(media(R"({ "maxCabinetFiles": 0 })").diags, "KOMPOU1503"));
}

TEST(component_guids_are_stable_across_versions) {
    auto a = lowerJson(definition("1.0.0"));
    auto b = lowerJson(definition("1.1.0"));
    CHECK(a.ok && b.ok);
    // Same resources -> same ComponentId, so upgrades keep reference counts right.
    CHECK_EQ(cell(a.result.db, "Component", "App", "ComponentId"), cell(b.result.db, "Component", "App", "ComponentId"));
    CHECK_EQ(cell(a.result.db, "Component", "Reg", "ComponentId"), cell(b.result.db, "Component", "Reg", "ComponentId"));
    CHECK(cell(a.result.db, "Component", "App", "ComponentId") != cell(a.result.db, "Component", "Reg", "ComponentId"));
    // A new version is a new product (major upgrade).
    CHECK(property(a.result.db, "ProductCode") != property(b.result.db, "ProductCode"));
    // ... and the same version always gives the same ProductCode.
    auto c = lowerJson(definition("1.0.0"));
    CHECK_EQ(property(a.result.db, "ProductCode"), property(c.result.db, "ProductCode"));
}

// The derived GUIDs are part of the 1.x compatibility promise (docs/compatibility.md): a package
// built by a later kompou must give the same resources the same ComponentId, or upgrades from
// packages built by an earlier kompou break the component rules. These values must never change.
TEST(derived_guids_are_frozen) {
    auto json = replaceAll(definition("1.0.0"), R"("components": {)",
                           R"("components": { "Data": { "directory": "INSTALLFOLDER", "feature": "Main", "createFolders": ["INSTALLFOLDER"] },)");
    auto a = lowerJson(json);
    CHECK(a.ok);
    CHECK_EQ(property(a.result.db, "ProductCode"), std::string("{407EF88E-E049-511C-B81B-A037706E4D20}"));
    CHECK_EQ(cell(a.result.db, "Component", "App", "ComponentId"), std::string("{604F05B3-2DA5-5A7F-BF88-BBA35E26F309}"));
    CHECK_EQ(cell(a.result.db, "Component", "Reg", "ComponentId"), std::string("{AEBCDA39-6A18-56F5-8013-0DBEF2BC92E7}"));
    CHECK_EQ(cell(a.result.db, "Component", "Data", "ComponentId"), std::string("{00CB3AE9-CB4F-5932-A2DB-B309A8E247A1}"));
    auto x86Json = replaceAll(definition("1.0.0"), R"("version": "1.0.0")", R"("version": "1.0.0", "platform": "x86")");
    auto x86 = lowerJson(replaceAll(x86Json, "ProgramFiles64Folder", "ProgramFilesFolder"));
    CHECK(x86.ok);
    CHECK_EQ(property(x86.result.db, "ProductCode"), std::string("{2E87F0C7-3F18-5CC0-BF1F-CCBC31E5AFC8}"));
    CHECK_EQ(cell(x86.result.db, "Component", "Reg", "ComponentId"), std::string("{D26EE3E9-4E4D-5BF5-AE32-5CADA1C068CC}"));
}

// Each folder in the user's profile is removed by a component: the first one in it, else the first one with a shortcut
// in it, else the first one below it.
TEST(profile_folders_are_removed_by_the_first_component) {
    auto component = [](const std::string& id, const std::string& directory, const std::string& extra = {}) {
        return "\"" + id + "\": { \"directory\": \"" + directory + R"(", "feature": "Main", "registry": [{ "root": "HKCU", "key": "Software\\Unit", "name": ")" +
               id + R"(", "value": "1", "keyPath": true }])" + extra + " }";
    };
    const std::string link = R"(, "shortcuts": [{ "directory": "MENU", "name": "Unit", "target": "[TOP]x.exe" }])";
    auto r = lowerJson(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "scope": "perUser",
                   "upgradeCode": "{6B1E2B7C-3C0B-4E55-9D3A-0C8F2E6A1B11}" },
      "directories": {
        "TOP": { "parent": "LocalAppDataFolder", "name": "Unit" }, "MID": { "parent": "TOP", "name": "mid" },
        "LOW": { "parent": "MID", "name": "low" }, "EMPTY": { "parent": "TOP", "name": "empty" },
        "MENU": { "parent": "ProgramMenuFolder", "name": "Unit" }
      },
      "features": { "Main": { "title": "Main" } },
      "components": { )" + component("A", "LOW", link) + ", " + component("B", "LOW") + ", " + component("C", "MENU") + ", " +
                       component("D", "TOP") + ", " + component("E", "TOP") + " } }");
    CHECK(r.ok);
    CHECK_EQ(cell(r.result.db, "RemoveFile", "rmdir.LOW", "Component_"), std::string("A"));
    CHECK_EQ(cell(r.result.db, "RemoveFile", "rmdir.MID", "Component_"), std::string("A"));
    CHECK_EQ(cell(r.result.db, "RemoveFile", "rmdir.TOP", "Component_"), std::string("D"));
    CHECK_EQ(cell(r.result.db, "RemoveFile", "rmdir.MENU", "Component_"), std::string("C"));
    CHECK_EQ(cell(r.result.db, "RemoveFile", "rmdir.EMPTY", "Component_"), std::string("<no row>"));
}

TEST(unknown_key_suggests_fix) {
    Diagnostics d;
    ir::Package pkg;
    auto json = definition("1.0.0", R"(, "componets": {})");
    ir::packageFromJson(json, fixtures(), pkg, d);
    bool found = false;
    for (auto& i : d.items)
        if (i.code == "KOMPOU0102") found = i.fix.find("components") != std::string::npos;
    CHECK(found);
}

TEST(bad_version_is_reported) {
    auto l = lowerJson(definition("1.300.0"));
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1002"));
}

// A macOS folder in a .msi build: the message says so, and the fix names the targets, not the folders of Windows.
TEST(mac_folder_in_msi_names_the_target) {
    auto check = [](const Lowered& l, const std::string& code, const std::string& choice) {
        CHECK(!l.ok);
        bool found = false;
        for (auto& i : l.diags.items)
            if (i.code == code)
                found = i.message.find("is a folder of macOS") != std::string::npos && i.fix.find("--target pkg") != std::string::npos &&
                        i.fix.find(choice) != std::string::npos;
        CHECK(found);
    };
    check(lowerJson(replaceAll(definition("1.0.0"), "ProgramFiles64Folder", "MacVST3Folder")), "KOMPOU1013",
          R"(parent: target() === "msi" ? "ProgramFiles64Folder" : "MacVST3Folder")");
    check(lowerJson(replaceAll(definition("1.0.0"), R"("directory": "INSTALLFOLDER")", R"("directory": "MacVST3Folder")")), "KOMPOU1033",
          R"(directory: target() === "msi" ? "ProgramFiles64Folder" : "MacVST3Folder")");
    auto withKey = [](const std::string& key) {
        return lowerJson(replaceAll(definition("1.0.0"), R"("file": "hello.txt")", R"("file": "hello.txt", )" + key));
    };
    check(withKey(R"("createFolders": ["MacVST3Folder"])"), "KOMPOU1071",
          R"(createFolders: [target() === "msi" ? "ProgramFiles64Folder" : "MacVST3Folder"])");
    // A .pkg has no shortcuts: the fix names the folders of Windows, not the target.
    auto shortcut = withKey(R"("shortcuts": [{ "directory": "MacApplicationsFolder", "name": "App", "target": "[#App]" }])");
    CHECK(!shortcut.ok && hasCode(shortcut.diags, "KOMPOU1060"));
    for (auto& i : shortcut.diags.items) {
        if (i.code != "KOMPOU1060") continue;
        CHECK(i.message.find("is a folder of macOS") != std::string::npos);
        CHECK(i.fix.find("ProgramMenuFolder") != std::string::npos && i.fix.find("--target") == std::string::npos);
    }
    // A folder that is not known at all is reported as before.
    auto typo = lowerJson(replaceAll(definition("1.0.0"), "ProgramFiles64Folder", "ProgramFilez64Folder"));
    CHECK(hasCode(typo.diags, "KOMPOU1013"));
    for (auto& i : typo.diags.items) CHECK(i.fix.find("--target") == std::string::npos);
}

TEST(missing_folder_of_a_definition_names_the_path) {
    auto work = std::filesystem::temp_directory_path() / ("kompou-unit-" + formatGuid(uuidV4()));
    std::filesystem::create_directories(work);
    // The fix of KOMPOU0202 for a plain CommonJS definition, which needs no esbuild.
    auto fixOf = [&](const std::string& statement) {
        std::ofstream(work / "installer.js", std::ios::binary) << "const k = require(\"kompou\");\n" << statement << "\n";
        frontend::Options opt;
        opt.entry = (work / "installer.js").u8string();
        std::string json, fix;
        Diagnostics d;
        CHECK(!frontend::evaluateDefinition(opt, json, d));
        for (auto& i : d.items)
            if (i.code == "KOMPOU0202") fix = i.fix;
        return fix;
    };
    for (auto statement : {R"(k.importDirectory("build/App.vst3", { directory: "D", feature: "F" });)", R"(k.importRegFile("app.reg");)"})
        CHECK(fixOf(statement).find("relative to the folder of installer.js") != std::string::npos);
    CHECK(fixOf("throw new Error(\"mine\");").find("Fix the error above") != std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(work, ec);
}

TEST(import_directory_leaves_out_the_packages_of_kompou_gui) {
    auto work = std::filesystem::temp_directory_path() / ("kompou-unit-" + formatGuid(uuidV4()));
    for (auto file : {"app.txt", "sub/tool.txt", "kompou-out/msi/installer.msi", "sub/Kompou-Out/pkg/installer.pkg", "my-kompou-out/kept.txt"}) {
        std::filesystem::create_directories((work / file).parent_path());
        std::ofstream(work / file, std::ios::binary) << "x";
    }
    // The warnings of a definition that imports `source`, and what it imports as JSON.
    std::string json;
    auto warningsOf = [&](const std::string& source, const std::string& options) {
        std::ofstream(work / "installer.js", std::ios::binary)
            << "const k = require(\"kompou\");\nmodule.exports = k.defineProduct(k.importDirectory(\"" << source
            << "\", { directory: \"D\", feature: \"F\"" << options << " }));\n";
        frontend::Options opt;
        opt.entry = (work / "installer.js").u8string();
        Diagnostics d;
        CHECK(frontend::evaluateDefinition(opt, json, d));
        std::string messages;
        for (auto& i : d.items)
            if (i.code == "KOMPOU0207") messages += i.message + "\n";
        return messages;
    };
    CHECK(warningsOf(".", "").find("2 file(s)") != std::string::npos);
    CHECK(json.find("app.txt") != std::string::npos && json.find("tool.txt") != std::string::npos && json.find("kept.txt") != std::string::npos);
    CHECK(json.find("installer.msi") == std::string::npos && json.find("installer.pkg") == std::string::npos);
    CHECK(json.find("\"kompou-out\"") == std::string::npos && json.find("\"Kompou-Out\"") == std::string::npos);  // nor its folders
    // Left out by the definition itself, or not included: nothing to say.
    CHECK_EQ(warningsOf(".", ", exclude: [\"kompou-out\"]"), std::string());
    CHECK_EQ(warningsOf(".", ", include: [\"*.txt\"]"), std::string());
    // The folder itself: imported as the definition says, with a warning.
    CHECK(warningsOf("kompou-out/msi", "").find("earlier builds") != std::string::npos);
    CHECK(json.find("installer.msi") != std::string::npos);
    std::error_code ec;
    std::filesystem::remove_all(work, ec);
}

TEST(multi_file_component_needs_key_path) {
    auto json = definition("1.0.0", R"(, "tables": {})");
    json = replaceAll(json, R"("file": "hello.txt")", R"("files": ["hello.txt", { "source": "hello.txt", "name": "copy.txt" }])");
    auto l = lowerJson(json);
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1037"));
}

TEST(missing_feature_is_reported) {
    auto json = replaceAll(definition("1.0.0"), R"("feature": "Main", "file")", R"("feature": "Mian", "file")");
    auto l = lowerJson(json);
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1035"));
}

TEST(raw_rows_are_validated) {
    // Property.Value is NOT NULL: _Validation-based checks catch it before msi.dll does.
    auto l = lowerJson(definition("1.0.0", R"(, "tables": { "Property": [{ "Property": "X" }] })"));
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU2002"));
}

TEST(per_user_scope_properties) {
    auto json = replaceAll(definition("1.0.0"), R"("version": "1.0.0",)", R"("version": "1.0.0", "scope": "perUser",)");
    // Per-user packages need HKCU key paths for profile folders; ProgramFiles64Folder is redirected.
    auto l = lowerJson(json);
    CHECK(l.ok);
    CHECK_EQ(property(l.result.db, "ALLUSERS"), std::string("2"));
    CHECK_EQ(property(l.result.db, "MSIINSTALLPERUSER"), std::string("1"));
}

TEST(versioned_and_unversioned_files) {
    // The CA host DLL has a VERSIONINFO resource; hello.txt has none.
    auto json = replaceAll(definition("1.0.0"), R"("Reg": {)",
                           std::string(R"("Dll": { "directory": "INSTALLFOLDER", "feature": "Main", "file": ")") +
                               KOMPOU_TEST_VERSIONED_FILE + R"(" }, "Reg": {)");
    auto l = lowerJson(json);
    for (auto& d : l.diags.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(d).c_str());
    CHECK(l.ok);
    auto& db = l.result.db;
    auto version = cell(db, "File", "Dll", "Version");
    CHECK(version.find('.') != std::string::npos);        // File.Version from VS_FIXEDFILEINFO
    CHECK(cell(db, "File", "Dll", "Language") != "");     // ICE60: versioned files need a language
    CHECK_EQ(cell(db, "File", "App", "Version"), std::string(""));
    CHECK(cell(db, "MsiFileHash", "App", "HashPart1") != "<no row>");  // unversioned: hashed
    CHECK_EQ(cell(db, "MsiFileHash", "Dll", "HashPart1"), std::string("<no row>"));
}

TEST(service_needs_file_key_path) {
    auto json = replaceAll(definition("1.0.0"), R"("keyPath": true }])",
                           R"("keyPath": true }], "services": [{ "name": "Svc" }])");
    auto l = lowerJson(json);
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1110"));
}

TEST(service_rows) {
    auto json = replaceAll(definition("1.0.0"), R"("file": "hello.txt" })",
                           R"("file": "hello.txt", "services": [{ "name": "Svc", "start": "delayedAuto", "dependencies": ["Tcpip"], "removeOn": "both" }] })");
    auto l = lowerJson(json);
    CHECK(l.ok);
    auto& db = l.result.db;
    CHECK_EQ(cell(db, "ServiceInstall", "App.svc0", "StartType"), std::string("2"));
    CHECK_EQ(cell(db, "ServiceInstall", "App.svc0", "Dependencies"), std::string("Tcpip[~][~]"));
    // start on install (1), stop on install+uninstall (2|32), delete on install+uninstall (8|128)
    CHECK_EQ(cell(db, "ServiceControl", "App.svc0.ctl", "Event"), std::string("171"));
    CHECK_EQ(cell(db, "MsiServiceConfig", "App.svc0.delayed", "ConfigType"), std::string("3"));
}

TEST(per_user_package_cannot_install_services) {
    auto json = replaceAll(definition("1.0.0"), R"("version": "1.0.0",)", R"("version": "1.0.0", "scope": "perUser",)");
    json = replaceAll(json, R"("file": "hello.txt" })", R"("file": "hello.txt", "services": [{ "name": "Svc" }] })");
    auto l = lowerJson(json);
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1111"));
}

TEST(search_property_must_be_public) {
    auto l = lowerJson(definition("1.0.0", R"(, "searches": { "lower": { "directory": { "path": "[WindowsFolder]" } } })"));
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1150"));
}

TEST(searches_are_secure_properties) {
    auto l = lowerJson(definition("1.0.0", R"(, "searches": { "PREV": { "registry": { "key": "Software\\Me", "name": "Dir", "as": "directory" } } })"));
    CHECK(l.ok);
    CHECK(property(l.result.db, "SecureCustomProperties").find("PREV") != std::string::npos);
    CHECK_EQ(cell(l.result.db, "RegLocator", "kompou.search.PREV", "Type"), std::string("16"));  // directory + 64-bit
}

TEST(duplicate_extension_is_reported) {
    auto json = replaceAll(definition("1.0.0"), R"("file": "hello.txt" })",
                           R"("file": "hello.txt", "extensions": [{ "extension": ".abc" }, { "extension": "ABC" }] })");
    auto l = lowerJson(json);
    CHECK(!l.ok);
    CHECK(hasCode(l.diags, "KOMPOU1134"));
}

} // namespace


#include "msi/Preview.h"
#include "msi/Ui.h"

#include <fstream>
#include <regex>
#include <sstream>

namespace {

TEST(conditions_follow_windows_installer_rules) {
    using kompou::msi::evaluateCondition;
    std::map<std::string, std::string> p = {{"Installed", "00:00:00"}, {"MODE", "Remove"}, {"N", "5"}, {"PATH", "C:\\App\\"}};
    CHECK(evaluateCondition("", p));
    CHECK(evaluateCondition("Installed", p));
    CHECK(!evaluateCondition("NOT Installed", p));
    CHECK(!evaluateCondition("UNSET", p));
    CHECK(evaluateCondition("NOT UNSET", p));
    CHECK(evaluateCondition("MODE = \"Remove\"", p));
    CHECK(!evaluateCondition("MODE = \"remove\"", p));
    CHECK(evaluateCondition("MODE ~= \"remove\"", p));
    CHECK(evaluateCondition("MODE <> \"Change\" AND N > 3", p));
    CHECK(evaluateCondition("N = 5 AND NOT (N < 5)", p));
    CHECK(evaluateCondition("N >< 4", p));           // bitwise AND of integers
    CHECK(evaluateCondition("PATH << \"C:\"", p));   // starts with
    CHECK(evaluateCondition("PATH >> \"App\\\"", p));
    CHECK(evaluateCondition("PATH >< \"App\"", p));  // contains
    CHECK(!evaluateCondition("UNSET = 1", p));
    CHECK(evaluateCondition("NOT (UNSET = 1)", p));
    CHECK(evaluateCondition("UNSET OR N = 5", p));
    CHECK(evaluateCondition("Installed AND (MODE = \"Repair\" OR MODE = \"Remove\")", p));
    CHECK(!evaluateCondition("N = 5 XOR MODE = \"Remove\"", p));
    CHECK(evaluateCondition("UNSET IMP N = 9", p));  // false implies anything
    CHECK(evaluateCondition("MODE <> 1", p));        // string vs integer: only <> holds
    CHECK(!evaluateCondition("MODE = 1", p));
}

// Conditions that no tool writes, of a package that is damaged or made to crash the reader.
TEST(conditions_that_are_damaged) {
    using kompou::msi::evaluateCondition;
    std::map<std::string, std::string> p = {{"N", "5"}};
    for (auto* text : {"N AND", "N OR", "NOT", "N =", "(", ")", "N ~", "\"", "N AND (", "%", "= ="}) evaluateCondition(text, p);
    auto nested = [](size_t n) { return std::string(n, '(') + "N = 5" + std::string(n, ')'); };
    CHECK(evaluateCondition(nested(150), p));
    evaluateCondition(nested(1000000), p);
    std::string nots;
    for (int i = 0; i < 100000; ++i) nots += "NOT ";
    CHECK(evaluateCondition(nots + "N = 5", p));
    CHECK(!evaluateCondition("NOT " + nots + "N = 5", p));
}

TEST(condition_feature_and_component_states) {
    using kompou::msi::ConditionStates;
    using kompou::msi::evaluateCondition;
    std::map<std::string, std::string> p;
    // Default: a first installation (requested local, not installed yet).
    CHECK(evaluateCondition("&Main = 3", p));
    CHECK(evaluateCondition("$App = 3 AND NOT (?App = 3)", p));
    // Uninstall: requested absent (2), installed locally (3).
    ConditionStates uninstall{2, 3};
    CHECK(evaluateCondition("&Main = 2", p, uninstall));
    CHECK(evaluateCondition("?App = 3 AND $App = 2", p, uninstall));
    CHECK(!evaluateCondition("$App = 3", p, uninstall));
}

TEST(preview_state_properties) {
    std::map<std::string, std::string> p{{"X", "1"}};
    CHECK(kompou::msi::previewStateProperties("install", p) && p.empty());
    CHECK(kompou::msi::previewStateProperties("remove", p) && p["REMOVE"] == "ALL" && p["Installed"] == "1");
    CHECK(!kompou::msi::previewStateProperties("upgrade", p));
}

TEST(ui_string_ids_match_msi_d_ts) {
    std::ifstream f(KOMPOU_TYPES_DTS, std::ios::binary);
    CHECK(f.good());
    std::stringstream ss;
    ss << f.rdbuf();
    std::string dts = ss.str();
    auto start = dts.find("export type UiStringId =");
    CHECK(start != std::string::npos);
    auto end = dts.find(';', start);
    std::string block = dts.substr(start, end - start);
    std::set<std::string> ts;
    std::regex lit("\"([A-Za-z0-9]+)\"");
    for (auto it = std::sregex_iterator(block.begin(), block.end(), lit); it != std::sregex_iterator(); ++it)
        ts.insert((*it)[1]);
    auto ids = kompou::msi::uiStringIds();
    std::set<std::string> cpp(ids.begin(), ids.end());
    for (auto& id : cpp)
        if (!ts.count(id)) std::printf("  UiStringId missing in msi.d.ts: %s\n", id.c_str());
    for (auto& id : ts)
        if (!cpp.count(id)) std::printf("  UiStringId only in msi.d.ts: %s\n", id.c_str());
    CHECK(ts == cpp);
}

TEST(cultures_from_windows_locales) {
    kompou::ir::Culture c;
    CHECK(kompou::ir::cultureFromName("ja-JP", c));
    CHECK_EQ(c.lcid, 1041);
    CHECK_EQ(c.codepage, 932);
    CHECK(kompou::ir::cultureFromName("de-de", c));
    CHECK_EQ(c.name, std::string("de-DE"));
    CHECK_EQ(c.lcid, 1031);
    CHECK_EQ(c.codepage, 1252);
    CHECK(kompou::ir::cultureFromLcid(1049, c));
    CHECK_EQ(c.name, std::string("ru-RU"));
    CHECK_EQ(c.codepage, 1251);
    CHECK(kompou::ir::cultureFromName("hi-IN", c));
    CHECK_EQ(c.codepage, 0);  // Unicode-only locale: product.codepage must be given
    CHECK(!kompou::ir::cultureFromName("ja", c));  // neutral: no region
    CHECK(!kompou::ir::cultureFromName("xx-YY", c));
    CHECK_EQ(kompou::ir::builtinTextLanguage("ja-JP"), std::string("ja"));
    CHECK_EQ(kompou::ir::builtinTextLanguage("en-GB"), std::string("en"));
    CHECK_EQ(kompou::ir::builtinTextLanguage("de-DE"), std::string(""));
}

TEST(loc_tokens_are_replaced) {
    kompou::ir::Culture c;
    kompou::ir::cultureFromName("de-DE", c);
    kompou::ir::StringFile sf;
    sf.path = "strings/de-DE.json";
    sf.strings = {{"Name", "Gr\xC3\xB6\xC3\x9F" "e"}, {"Docs", "Hilfe"}};
    std::string json = R"j({"product":{"name":"!(loc.Name)","description":"!(loc.Name) - !(loc.Docs) !(loc.)"},"n":[1,"!(loc.Docs)"]})j";
    std::vector<kompou::ir::LocUse> uses;
    kompou::Diagnostics d;
    CHECK(kompou::ir::substituteLoc(json, c, sf, "strings", uses, d));
    CHECK(json.find("!(loc.Name)") == std::string::npos);
    CHECK(json.find("Hilfe") != std::string::npos);
    CHECK(json.find("!(loc.)") != std::string::npos);  // not an id: left as it is
    CHECK_EQ(uses.size(), size_t(4));
    CHECK_EQ(uses[0].where, std::string("definition.product.name"));
    CHECK_EQ(uses[3].where, std::string("definition.n[1]"));

    std::string bad = R"j({"product":{"name":"!(loc.Nam)"}})j";
    kompou::Diagnostics d2;
    CHECK(!kompou::ir::substituteLoc(bad, c, sf, "strings", uses, d2));
    CHECK(d2.hasErrors());
}

// Practices (practice/Practices.h): paths given to a command come first and take the place of a practice with the
// same id; a file that is not a practice is reported, not used.
TEST(practices_from_a_path_come_first) {
    namespace fs = std::filesystem;
    fs::path dir = fs::temp_directory_path() / ("kompou-practices-" + kompou::formatGuid(kompou::uuidV4()));
    fs::create_directories(dir);
    auto write = [&](const char* name, const std::string& text) { std::ofstream(dir / name, std::ios::binary) << text; };
    write("audio-plugin.json", R"({"format":"kompou-practice/1","id":"audio-plugin","title":{"en":"Mine","ja":"自分の"}})");
    write("service.json", R"({"format":"kompou-practice/1","id":"service","title":{"en":"Services"}})");
    write("broken.json", R"({"format": )");
    write("future.json", R"({"format":"kompou-practice/9","id":"future","title":{"en":"x"}})");
    write("misnamed.json", R"({"format":"kompou-practice/1","id":"other","title":{"en":"x"}})");
    write("practice.schema.json", R"({"$schema":"http://json-schema.org/draft-07/schema#"})");

    // The folder twice (as a folder and through one of its files): each file is listed once.
    auto c = kompou::practice::load({dir.u8string(), (dir / "service.json").u8string()});
    auto find = [&](const std::string& id, bool used) -> const kompou::practice::Practice* {
        for (const auto& p : c.practices)
            if (p.id == id && p.hiddenBy.empty() == used && fs::u8path(p.path).parent_path() == dir) return &p;
        return nullptr;
    };
    const auto* mine = find("audio-plugin", true);
    CHECK(mine != nullptr);
    if (mine) {
        CHECK(mine->origin == kompou::practice::Origin::CommandLine);
        CHECK_EQ(mine->titleJa, std::string("自分の"));
    }
    CHECK(find("service", true) != nullptr);
    int services = 0;
    for (const auto& p : c.practices) services += p.id == "service" && fs::u8path(p.path).parent_path() == dir;
    CHECK_EQ(services, 1);
    // Kompou's own audio-plugin, when this build finds it, is listed as not used.
    for (const auto& p : c.practices)
        if (p.id == "audio-plugin" && p.isVendor()) CHECK(!p.hiddenBy.empty());
    auto problem = [&](const char* name) {
        for (const auto& p : c.problems)
            if (fs::u8path(p.path).filename() == name) return true;
        return false;
    };
    CHECK(problem("broken.json"));
    CHECK(problem("future.json"));
    CHECK(problem("misnamed.json"));
    CHECK(!problem("practice.schema.json"));
    CHECK(!c.places.empty() && c.places[0].origin == kompou::practice::Origin::CommandLine);
    std::error_code ec;
    fs::remove_all(dir, ec);
}

// A definition from a practice (practice/Generate.h), with Kompou's audio-plugin practice: what each parameter is for,
// the folders of each format and scope, a folder the user enters, the names made safe for folders, and the answers
// that are missing or wrong.
TEST(practice_makes_a_definition) {
    namespace practice = kompou::practice;
    const std::string file = std::string(KOMPOU_TEST_FIXTURES) + "/../../practices/audio-plugin.json";
    auto form = practice::readForm(file);
    CHECK(form.error.empty());
    std::map<std::string, std::string> roles;
    for (const auto& q : form.questions) roles[q.id] = q.role + "/" + q.type + "/" + q.target;
    CHECK_EQ(roles["formats"], std::string("targets/choices/"));
    CHECK_EQ(roles["scope"], std::string("scope/choice/"));
    CHECK_EQ(roles["archs"], std::string("archs/choices/"));
    CHECK_EQ(roles["aaxFolder"], std::string("/folder/aax"));
    CHECK_EQ(roles["plugin"], std::string("/name/"));
    // A note goes with the question, in en and ja: archs warns that 32-bit hosts do not find x86 per machine.
    for (const auto& q : form.questions)
        if (q.id == "archs") CHECK(q.noteEn.find("x86-win") != std::string::npos && !q.noteJa.empty());
    CHECK(practice::toJson(form).find("\"note\":{\"en\":\"x86 (x86-win)") != std::string::npos);
    // Audio Unit is described but not offered: macOS only.
    CHECK(form.unsupported.size() == 1 && form.unsupported[0].id == "au" && form.unsupported[0].platformName == "macOS");

    auto has = [](const practice::Generated& g, const std::string& text) { return g.installerTs.find(text) != std::string::npos; };
    auto error = [](const practice::Generated& g, const std::string& text) {
        for (const auto& e : g.errors)
            if (e.find(text) != std::string::npos) return true;
        return false;
    };
    std::map<std::string, std::string> base = {{"vendor", "Kompou tests"}, {"plugin", "A/B: C"}};

    // Per machine, the default formats (VST3, CLAP): Common Files; "/" and ":" become "_" in the names of folders and
    // files, not in the product's name.
    auto g = practice::generate(file, base);
    CHECK(g.errors.empty());
    CHECK(has(g, "Vst3Folder: { parent: \"CommonFiles64Folder\", name: \"VST3\" }"));
    CHECK(has(g, "Vst3Bundle: { parent: \"Vst3Folder\", name: \"A_B_ C.vst3\" }"));
    CHECK(has(g, "ClapFolder: { parent: \"CommonFiles64Folder\", name: \"CLAP\" }"));
    CHECK(has(g, "name: \"A/B: C\","));
    CHECK(has(g, "manufacturer: \"Kompou tests\","));
    CHECK(has(g, "include: [\"desktop.ini\"], file: { system: true, readOnly: true, hidden: true }"));
    CHECK(!has(g, "userKeyPaths"));
    CHECK(!has(g, "Lv2Folder"));

    // Per user: %LOCALAPPDATA%\Programs\Common, and a HKCU key path for each component.
    auto user = base;
    user["scope"] = "perUser";
    g = practice::generate(file, user);
    CHECK(g.errors.empty());
    CHECK(has(g, "ProgramsFolder: { parent: \"LocalAppDataFolder\", name: \"Programs\" }"));
    CHECK(has(g, "...userKeyPaths(vst3.components)"));
    CHECK(has(g, "scope: \"perUser\""));

    // AAX: the folder the user entered, below a standard folder whichever way it is written.
    auto aax = base;
    aax["formats"] = "aax";
    for (const char* folder : {"%CommonProgramFiles%\\Avid\\Audio\\Plug-Ins", "C:\\Program Files\\Common Files\\Avid\\Audio\\Plug-Ins\\",
                               "CommonFiles64Folder/Avid/Audio/Plug-Ins"}) {
        aax["aaxFolder"] = folder;
        g = practice::generate(file, aax);
        CHECK(g.errors.empty());
        CHECK(has(g, "AvidFolder: { parent: \"CommonFiles64Folder\", name: \"Avid\" }"));
        CHECK(has(g, "AaxFolder: { parent: \"AudioFolder\", name: \"Plug-Ins\" }"));
    }

    // What is missing or wrong, all of it at once.
    g = practice::generate(file, {{"formats", "vst3,au"}, {"color", "red"}});
    CHECK(g.installerTs.empty());
    CHECK(error(g, "give vendor"));
    CHECK(error(g, "give plugin"));
    CHECK(error(g, "au is not one of"));
    CHECK(error(g, "no parameter color"));
    aax.erase("aaxFolder");
    CHECK(error(practice::generate(file, aax), "give aaxFolder"));
    aax["aaxFolder"] = "D:\\Plug-Ins";
    CHECK(error(practice::generate(file, aax), "below a standard folder"));
    aax["aaxFolder"] = "%CommonProgramFiles%\\Avid";
    aax["scope"] = "perUser";
    CHECK(error(practice::generate(file, aax), "AAX is not installed per user"));
}

#if defined(__linux__)
// The user's folders on Linux (porting/common/src/core/Process.cpp): settings in $XDG_CONFIG_HOME, else ~/.config;
// Documents from XDG_DOCUMENTS_DIR of user-dirs.dirs ("$HOME/..." or absolute), else ~/Documents, else the home folder.
TEST(user_folders_follow_xdg) {
    namespace fs = std::filesystem;
    fs::path home = fs::temp_directory_path() / ("kompou-home-" + kompou::formatGuid(kompou::uuidV4()));
    fs::create_directories(home / ".config");
    auto saved = [](const char* name) {
        const char* v = std::getenv(name);
        return std::make_pair(v != nullptr, std::string(v ? v : ""));
    };
    auto savedHome = saved("HOME"), savedConfig = saved("XDG_CONFIG_HOME");
    setenv("HOME", home.c_str(), 1);
    unsetenv("XDG_CONFIG_HOME");
    auto dirs = [&](const std::string& line) {
        std::ofstream(home / ".config" / "user-dirs.dirs", std::ios::binary | std::ios::trunc)
            << "# written by xdg-user-dirs-update\nXDG_DESKTOP_DIR=\"$HOME/Desktop\"\n" << line << "\n";
    };

    CHECK_EQ(kompou::userSettingsFolder(), (home / ".config").string());
    // No user-dirs.dirs and no ~/Documents: the home folder.
    CHECK_EQ(kompou::documentsFolder(), home.string());
    fs::create_directories(home / "Documents");
    CHECK_EQ(kompou::documentsFolder(), (home / "Documents").string());
    dirs("XDG_DOCUMENTS_DIR=\"$HOME/ドキュメント\"");
    CHECK_EQ(kompou::documentsFolder(), (home / "ドキュメント").string());
    dirs("  XDG_DOCUMENTS_DIR=\"/srv/docs/\"");
    CHECK_EQ(kompou::documentsFolder(), std::string("/srv/docs"));
    // Documents set to the home folder means none: ~/Documents as without the line.
    dirs("XDG_DOCUMENTS_DIR=\"$HOME/\"");
    CHECK_EQ(kompou::documentsFolder(), (home / "Documents").string());
    // A relative path is not one (xdg-user-dirs writes "$HOME/..." or an absolute path).
    dirs("XDG_DOCUMENTS_DIR=\"docs\"");
    CHECK_EQ(kompou::documentsFolder(), (home / "Documents").string());

    // $XDG_CONFIG_HOME (absolute) is the settings folder, and user-dirs.dirs is read from there.
    fs::path config = home / "config";
    fs::create_directories(config);
    setenv("XDG_CONFIG_HOME", config.c_str(), 1);
    CHECK_EQ(kompou::userSettingsFolder(), config.string());
    std::ofstream(config / "user-dirs.dirs", std::ios::binary) << "XDG_DOCUMENTS_DIR=\"$HOME/Papers\"\n";
    CHECK_EQ(kompou::documentsFolder(), (home / "Papers").string());
    CHECK_EQ(kompou::practice::addedPathsFile(), (config / "kompou" / "practices.json").string());
    setenv("XDG_CONFIG_HOME", "relative", 1);
    CHECK_EQ(kompou::userSettingsFolder(), (home / ".config").string());

    auto restore = [](const char* name, const std::pair<bool, std::string>& v) {
        if (v.first) setenv(name, v.second.c_str(), 1);
        else unsetenv(name);
    };
    restore("HOME", savedHome);
    restore("XDG_CONFIG_HOME", savedConfig);
    std::error_code ec;
    fs::remove_all(home, ec);
}
#endif

// ---------------------------------------------------------------------------
// macOS packages (src/pkg): the folders and the checks of --target pkg / dmg

struct MacChecked {
    bool ok = false;
    Diagnostics diags;
    ir::Package pkg;
    pkg::Layout layout;
};

MacChecked macCheck(const std::string& json, const std::string& target = "pkg") {
    MacChecked m;
    if (!ir::packageFromJson(json, fixtures(), m.pkg, m.diags)) return m;
    m.ok = pkg::check(m.pkg, target, m.layout, m.diags);
    return m;
}

/// A VST3 plug-in bundle in MacVST3Folder; `product`, `macos` and `more` (top-level keys) are added.
std::string macDefinition(const std::string& more = {}, const std::string& macos = R"("pkg": { "identifier": "com.example.unit" })",
                          const std::string& product = {}) {
    return R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}")" + product + R"( },
      "directories": { "PLUGIN": { "parent": "MacVST3Folder", "name": "Unit.vst3" },
                       "CONTENTS": { "parent": "PLUGIN", "name": "Contents" } },
      "features": { "VST3": { "title": "VST3" } },
      "macos": { )" + macos + R"( })" + more + "}";
}

std::string macComponents(const std::string& extra) {
    return R"(, "components": { "Bin": { "directory": "CONTENTS", "feature": "VST3", "file": "hello.txt" )" + extra + " } }";
}

TEST(mac_folders_and_paths) {
    auto m = macCheck(macDefinition(macComponents("")));
    CHECK(m.ok);
    CHECK_EQ(m.layout.paths["CONTENTS"], std::string("/Library/Audio/Plug-Ins/VST3/Unit.vst3/Contents"));
    CHECK_EQ(m.layout.components, size_t(1));
    CHECK_EQ(m.layout.files, size_t(1));
    CHECK(pkg::findMacFolder("MacComponentsFolder") != nullptr);
    CHECK(pkg::findMacFolder("ProgramFiles64Folder") == nullptr);
    CHECK(pkg::findMacFolder("MacLaunchDaemonsFolder")->systemOnly);
    // installLocations replaces the path of a folder.
    auto moved = macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "installLocations": { "MacVST3Folder": "/Users/Shared/VST3" } })"));
    CHECK(moved.ok);
    CHECK_EQ(moved.layout.paths["PLUGIN"], std::string("/Users/Shared/VST3/Unit.vst3"));
}

TEST(mac_identifier_and_versions) {
    CHECK(hasCode(macCheck(macDefinition(macComponents(""), R"("dmg": {})")).diags, "KOMPOU1700"));
    CHECK(hasCode(macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "unit" })")).diags, "KOMPOU1701"));
    CHECK(hasCode(macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "minimumSystemVersion": "eleven" })")).diags, "KOMPOU1707"));
    CHECK(macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "minimumSystemVersion": "10.15.7" })")).ok);
    // The version of the packages: macos.pkg.version, else product.version.
    auto version = [](const std::string& v) {
        return macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit", "version": ")" + v + "\" }"));
    };
    for (auto good : {"1", "1.2", "1.2.3", "1.2.3.4", "2026.12.19"}) CHECK(version(good).ok);
    for (auto bad : {"abc", "1.0-beta", "1..2", "1.", ".1", "1.2.3.4.5", " 1.0"}) CHECK(hasCode(version(bad).diags, "KOMPOU1716"));
    auto ofProduct = macCheck(R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0-beta",
        "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" }, "macos": { "pkg": { "identifier": "com.example.unit" } } })");
    CHECK(hasCode(ofProduct.diags, "KOMPOU1716"));
    CHECK(pkg::isReverseDnsIdentifier("com.example.synth-plugin"));
    CHECK(!pkg::isReverseDnsIdentifier("com..example"));
    CHECK(!pkg::isReverseDnsIdentifier("com.example_synth"));
    // The processors: arm64 and x86_64 only (the reader reports others).
    CHECK(hasCode(macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "hostArchitectures": ["x64"] })")).diags, "KOMPOU0105"));
}

TEST(mac_install_locations) {
    auto m = macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "installLocations": { "ProgramFiles64Folder": "/Applications", "MacCLAPFolder": "Library/CLAP" } })"));
    CHECK(hasCode(m.diags, "KOMPOU1702"));
    CHECK(hasCode(m.diags, "KOMPOU1703"));
}

TEST(mac_previous_features) {
    auto with = [](const std::string& previous) {
        return macCheck(macDefinition(R"(, "components": { "Bin": { "directory": "CONTENTS", "feature": "VST3", "file": "hello.txt" } })",
                                      R"("pkg": { "identifier": "com.example.unit", "previousFeatures": )" + previous + " }"));
    };
    CHECK(with("{}").ok);
    CHECK(with(R"({ "Old_1": [], "Plug-in": ["VST3"], "Synth": ["VST3"] })").ok);
    CHECK(hasCode(with(R"({ "a b": [] })").diags, "KOMPOU1714"));
    CHECK(hasCode(with(R"({ "vst3": [] })").diags, "KOMPOU1714"));             // a feature of today
    CHECK(hasCode(with(R"({ "Old": [], "old": [] })").diags, "KOMPOU1714"));   // one package
    CHECK(hasCode(with(R"({ "Old": ["Vst3"] })").diags, "KOMPOU1714"));        // no such feature
    CHECK(hasCode(with(R"({ "Old": "VST3" })").diags, "KOMPOU0104"));
    CHECK(hasCode(with(R"({ "Old": [1] })").diags, "KOMPOU0104"));
    CHECK(hasCode(with(R"(["Old"])").diags, "KOMPOU0101"));
    // A feature without files has no receipt: it cannot stand for another.
    auto heading = macCheck(R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
        "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" }, "features": { "Group": {} },
        "macos": { "pkg": { "identifier": "com.example.unit", "previousFeatures": { "Old": ["Group"] } } } })");
    CHECK(hasCode(heading.diags, "KOMPOU1714"));
}

/// Features One, Two (with files) and Group (without), and these entries of macos.pkg.
std::string identifiersDefinition(const std::string& pkg) {
    return R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "D": { "parent": "MacApplicationSupportFolder", "name": "Unit" } }, "features": { "Group": {}, "One": { "parent": "Group" }, "Two": {} },
      "components": { "One": { "directory": "D", "feature": "One", "file": "hello.txt" },
                      "Two": { "directory": "D", "feature": "Two", "files": [{ "source": "hello.txt", "name": "two.txt" }] } },
      "macos": { "pkg": { "identifier": "com.example.unit", )" + pkg + " } } }";
}

TEST(mac_package_identifiers) {
    auto with = [](const std::string& entries, const std::string& more = {}) { return macCheck(identifiersDefinition(R"("packageIdentifiers": )" + entries + more)); };
    CHECK(with("{}").ok);
    CHECK(with(R"({ "One": "com.example.Unit_One.pkg", "Two": "Unit Two", "Old": "org.example.old+1" }, "previousFeatures": { "Old": ["One"] })").ok);
    CHECK(hasCode(with(R"({ "One": 1 })").diags, "KOMPOU0104"));
    for (auto* key : {"Three", "one", "Old", "Group"}) CHECK(hasCode(with(R"({ ")" + std::string(key) + R"(": "com.example.x" })").diags, "KOMPOU1721"));
    for (auto* id : {"", " a", "a ", "-a", ".a", "a/b", "a'b", R"(a\"b)", R"(a\nb)", "a&b", R"(a\\b)", "\xC3\xA9"})
        CHECK(hasCode(with(R"({ "One": ")" + std::string(id) + R"(" })").diags, "KOMPOU1721"));
    CHECK(!pkg::isPackageIdentifier(std::string(201, 'a')) && pkg::isPackageIdentifier(std::string(200, 'a')));
    // One package each: with another feature, an earlier one, the scripts, the uninstaller and what removes a feature.
    const std::string clashes[] = {
        R"({ "One": "a.b", "Two": "A.B" })", R"({ "One": "com.example.unit.TWO" })", R"({ "One": "com.example.unit.uninstaller" })",
        R"({ "One": "com.example.unit.preinstall" }, "preinstall": "hello.txt")", R"({ "One": "a", "Two": "a-leftout" })",
        R"({ "Old": "com.example.unit.one" }, "previousFeatures": { "Old": ["Two"] })", R"({ "One": "com.example.unit.old" }, "previousFeatures": { "Old": [] })",
        R"({ "Old": "a", "One": "A-previous" }, "previousFeatures": { "Old": [] })"};
    for (auto& entries : clashes) {
        auto m = with(entries);
        CHECK(!m.ok && m.diags.count(Severity::Error) == 1 && hasCode(m.diags, "KOMPOU1710"));
    }
    // Two features that change places, and one that takes over the package of an earlier one.
    CHECK(with(R"({ "One": "com.example.unit.two", "Two": "com.example.unit.one" })").ok);
    CHECK(with(R"({ "One": "com.example.unit.old" })").ok);
}

TEST(mac_uninstaller_settings) {
    auto with = [](const std::string& pkg, const std::string& product = {}, const std::string& target = "pkg") {
        return macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit", )" + pkg + " }", product), target);
    };
    CHECK(with(R"("uninstaller": false)").ok);
    CHECK(hasCode(with(R"("uninstaller": true)").diags, "KOMPOU0104"));  // the default: only false, or the settings
    CHECK(with(R"("uninstaller": { "script": "hello.txt" })").ok);
    CHECK(hasCode(with(R"("uninstaller": { "scripts": "x" })").diags, "KOMPOU0102"));
    CHECK(hasCode(with(R"("uninstaller": { "script": "no-such-file" })").diags, "KOMPOU1709"));
    CHECK(with(R"("uninstaller": { "script": "hello.txt" })", R"(, "scope": "perUserOrMachine")").ok);
    // postinstall without a script that undoes it: a warning, unless there is no uninstaller.
    CHECK(hasCode(with(R"("postinstall": "hello.txt")").diags, "KOMPOU1713"));
    CHECK(with(R"("postinstall": "hello.txt")").ok);
    CHECK(!hasCode(with(R"("postinstall": "hello.txt", "uninstaller": { "script": "hello.txt" })").diags, "KOMPOU1713"));
    CHECK(!hasCode(with(R"("postinstall": "hello.txt", "uninstaller": false)").diags, "KOMPOU1713"));
    CHECK(hasCode(with(R"("postinstall": "hello.txt")", {}, "dmg").diags, "KOMPOU1713"));  // it is in the .dmg
    // The package <identifier>.uninstaller is the uninstaller's.
    auto clash = [](const std::string& uninstaller) {
        return hasCode(macCheck(R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
            "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" }, "features": { "Uninstaller": {} },
            "macos": { "pkg": { "identifier": "com.example.unit")" + uninstaller + " } } }").diags, "KOMPOU1710");
    };
    CHECK(clash(""));
    CHECK(!clash(R"(, "uninstaller": false)"));
}

TEST(mac_dmg_settings) {
    auto with = [](const std::string& dmg) {
        return macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit" }, "dmg": { )" + dmg + " }"), "dmg");
    };
    CHECK(with(R"("window": { "width": 640, "height": 400 }, "iconSize": 96)").ok);
    CHECK(with(R"("window": { "width": 100, "height": 10000 }, "iconSize": 16)").ok);
    CHECK(with(R"("iconSize": 512)").ok);
    CHECK(hasCode(with(R"("window": { "width": 640 })").diags, "KOMPOU0103"));
    CHECK(hasCode(with(R"("window": {})").diags, "KOMPOU0103"));
    for (auto size : {"-640", "0", "99", "10001"})
        CHECK(hasCode(with(R"("window": { "height": 400, "width": )" + std::string(size) + " }").diags, "KOMPOU0105"));
    for (auto size : {"-1", "0", "15", "513"}) CHECK(hasCode(with(R"("iconSize": )" + std::string(size)).diags, "KOMPOU0105"));
}

TEST(mac_windows_folders_and_directories) {
    auto m = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "WIN": { "parent": "ProgramFiles64Folder", "name": "Unit" },
                       "LOST": { "parent": "NoSuchFolder", "name": "Lost" },
                       "A": { "parent": "B", "name": "a" }, "B": { "parent": "A", "name": "b" },
                       "MacVST3Folder": { "parent": "MacLibraryFolder", "name": "VST3" },
                       "BAD": { "parent": "MacLibraryFolder", "name": "a/b" } },
      "features": { "Main": { "title": "Main" } },
      "components": { "C": { "directory": "CommonAppDataFolder", "feature": "Main", "file": "hello.txt" },
                      "D": { "directory": "Nowhere", "feature": "Main", "file": "hello.txt" } },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
    CHECK(!m.ok);
    for (auto code : {"KOMPOU1704", "KOMPOU1013", "KOMPOU1014", "KOMPOU1011", "KOMPOU1015", "KOMPOU1033"}) CHECK(hasCode(m.diags, code));
}

TEST(mac_windows_only_declarations) {
    auto m = macCheck(macDefinition(macComponents(R"(, "condition": "VersionNT",
        "registry": [{ "key": "Software\\Unit", "name": "x", "value": "1" }],
        "shortcuts": [{ "directory": "ProgramMenuFolder", "name": "Unit", "target": "[#Bin]" }],
        "duplicateFiles": [{ "file": "Bin", "name": "copy.txt" }])") +
                                    R"(, "launchConditions": [{ "condition": "VersionNT >= 603", "message": "Windows 8.1" }])"));
    CHECK(!m.ok);
    size_t windowsOnly = 0;
    for (auto& i : m.diags.items) windowsOnly += i.code == "KOMPOU1705";
    CHECK_EQ(windowsOnly, size_t(4));  // condition, registry, shortcuts, launchConditions
    CHECK(hasCode(m.diags, "KOMPOU1706"));  // duplicateFiles
    auto f = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "features": { "Main": { "conditions": [{ "level": 0, "condition": "NOT X" }], "configurableDirectory": "APPDIR" } },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
    CHECK(hasCode(f.diags, "KOMPOU1705"));
    CHECK(hasCode(f.diags, "KOMPOU1706"));
}

TEST(mac_scope_files_and_features) {
    // A folder of the whole computer in a package that can be installed for one user.
    auto user = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "scope": "perUser",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "features": { "Main": { "title": "Main" } },
      "components": { "Daemon": { "directory": "MacLaunchDaemonsFolder", "feature": "Main", "file": "hello.txt" } },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
    CHECK(hasCode(user.diags, "KOMPOU1708"));
    // Missing files: a page of the installer, a payload file, the background of the disk image (dmg only).
    auto missing = macCheck(macDefinition(R"(, "components": { "Bin": { "directory": "CONTENTS", "feature": "VST3",
        "file": "no-such-file.bin" } })", R"("pkg": { "identifier": "com.example.unit", "welcome": "no-such-welcome.txt" },
        "dmg": { "background": "no-such-background.png" })"));
    CHECK(hasCode(missing.diags, "KOMPOU1709"));
    CHECK(hasCode(missing.diags, "KOMPOU1043"));
    size_t pkgMissing = 0;
    for (auto& i : missing.diags.items) pkgMissing += i.code == "KOMPOU1709";
    CHECK_EQ(pkgMissing, size_t(1));
    auto dmg = macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit" },
        "dmg": { "background": "no-such-background.png" })"), "dmg");
    CHECK(hasCode(dmg.diags, "KOMPOU1709"));
    // Components need features; the features of a component must exist.
    auto noFeatures = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "components": { "Bin": { "directory": "MacApplicationsFolder", "file": "hello.txt" } },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
    CHECK(hasCode(noFeatures.diags, "KOMPOU1030"));
    CHECK(hasCode(macCheck(macDefinition(R"(, "components": { "Bin": { "directory": "CONTENTS", "feature": "AU",
        "file": "hello.txt" } })")).diags, "KOMPOU1035"));
}

// ---------------------------------------------------------------------------
// Reading packages of anyone back (kompou import)

std::string readBytes(const std::filesystem::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), {});
}

void writeBytes(const std::filesystem::path& p, const std::string& bytes) {
    std::filesystem::create_directories(p.parent_path());
    std::ofstream(p, std::ios::binary) << bytes;
}

/// The folder of the files of this run: the unit tests of another build may run at the same time. main() removes it when
/// every test passed.
const std::filesystem::path& scratchRoot() {
    static const auto root = std::filesystem::temp_directory_path() / ("kompou-unit-" + formatGuid(uuidV4()).substr(1, 8));
    return root;
}

/// A folder of its own for a test, empty.
std::filesystem::path scratch(const std::string& name) {
    auto dir = scratchRoot() / name;
    std::error_code ec;
    std::filesystem::remove_all(dir, ec);
    std::filesystem::create_directories(dir);
    return dir;
}

/// The lines of a definition up to its import that are not a `//` comment, by what ends a line in JavaScript.
std::vector<std::string> codeBeforeImport(std::string text) {
    for (auto* end : {"\r", "\xE2\x80\xA8", "\xE2\x80\xA9"}) text = replaceAll(text, end, "\n");
    std::vector<std::string> out;
    for (auto& line : split(text, '\n')) {
        if (startsWith(line, "import ")) return out;
        if (!startsWith(line, "//")) out.push_back(line);
    }
    out.push_back("<no import>");
    return out;
}

struct MsiImport {
    bool built = false, ok = false;
    msi::ImportReport report;
    Diagnostics diags;
    std::string definition;  // the installer.ts written
};

/// Builds `json` into `package`, with its tables changed by `change` as another tool could write them.
bool buildChangedMsi(const std::string& json, const std::filesystem::path& package, const std::function<void(msi::LowerResult&)>& change) {
    bool built = false;
    auto work = scratch("changed-msi-work");
    ir::Package pkg;
    msi::LowerOptions lo;
    lo.workDir = work.u8string();
    msi::LowerResult l;
    Diagnostics d;
    try {
        if (ir::packageFromJson(json, fixtures(), pkg, d) && msi::lower(pkg, lo, l, d)) {
            for (auto& cab : l.cabinets) {
                auto path = (work / std::filesystem::u8path(cab.name)).u8string();
                msi::buildCabinet(path, cab.entries, "mszip");
                if (l.embedCabinets) l.db.streams.emplace_back(cab.name, path);
            }
            change(l);
            std::filesystem::create_directories(package.parent_path());
            msi::writeDatabase(l.db, package.u8string(), d);
            built = !d.hasErrors();
        }
    } catch (const FatalError& e) {
        d.add(e.diag);
    }
    for (auto& i : d.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(i).c_str());
    CHECK(built);
    return built;
}

/// Imports the package of buildChangedMsi() into `out`/installer.ts.
MsiImport importChangedMsi(const std::string& json, const std::filesystem::path& package, const std::filesystem::path& out,
                           const std::function<void(msi::LowerResult&)>& change) {
    MsiImport r;
    r.built = buildChangedMsi(json, package, change);
    if (!r.built) return r;
    msi::ImportOptions opt;
    opt.msiPath = package.u8string();
    opt.outPath = (out / "installer.ts").u8string();
    r.ok = msi::importPackage(opt, r.report, r.diags);
    r.definition = readBytes(out / "installer.ts");
    return r;
}

// The strings of a package that go into comments of the definition do not become code, which a build would run.
TEST(msi_import_comments) {
    auto dir = scratch("import-msi-comments");
    for (std::string end : {"\r", "\n", "\xE2\x80\xA8", "\xE2\x80\xA9"}) {
        auto r = importChangedMsi(definition("1.0.0"), dir / std::filesystem::u8path("a\xE2\x80\xA8throw 1; b.msi"), dir / "out",
                                  [&](msi::LowerResult& l) {
                                      l.db.codepage = l.db.summary.codepage = 65001;  // 1252 has no U+2028
                                      l.db.summary.subject = "Unit" + end + "throw new Error('code ran'); //";
                                  });
        CHECK(r.ok);
        CHECK(r.definition.find("Subject 'Unit throw new Error('code ran'); //'") != std::string::npos);
        CHECK_EQ(join(codeBeforeImport(r.definition), "|"), std::string());
        std::error_code ec;
        std::filesystem::remove_all(dir / "out", ec);
    }
}

// Nor do the strings of a practice, which may come from somebody else.
TEST(practice_strings_stay_comments) {
    namespace practice = kompou::practice;
    auto dir = scratch("practice-strings");
    const std::string original = readBytes(std::filesystem::u8path(KOMPOU_TEST_FIXTURES) / "../../practices/audio-plugin.json");
    CHECK(!original.empty());
    auto generated = [&](const std::string& from, const std::string& to) {
        CHECK(original.find(from) != std::string::npos);
        writeBytes(dir / "audio-plugin.json", replaceAll(original, from, to));
        return practice::generate((dir / "audio-plugin.json").u8string(), {{"vendor", "Kompou tests"}, {"plugin", "Synth"}});
    };
    // The title of a target is in a // line and in a /** */ comment.
    for (std::string end : {"\\n", "\\r", "\\u2028", "\\u2029", "*/"}) {
        auto g = generated("\"title\": \"VST3\"", "\"title\": \"VST3" + end + "globalThis.injected = 1; //\"");
        CHECK(g.errors.empty() && !g.installerTs.empty());
        int found = 0;
        for (auto& line : split(replaceAll(g.installerTs, "\r", "\n"), '\n')) {
            if (line.find("globalThis.injected") == std::string::npos) continue;
            ++found;
            if (line.find("title: \"") != std::string::npos) continue;  // a string, which may hold U+2028 and U+2029
            CHECK(startsWith(line, "//") || startsWith(line, "/** ") || startsWith(line, " * "));
            CHECK(line.find("\xE2\x80\xA8") == std::string::npos && line.find("\xE2\x80\xA9") == std::string::npos);
            if (!startsWith(line, "//")) CHECK(line.find("*/") == std::string::npos || line.find("*/") + 2 == line.size());
        }
        CHECK(found >= 3);  // the title of the feature, a // line and a /** */ comment
    }
    // An attribute of a bundle's file becomes a key of the definition.
    auto g = generated("\"readOnly\"", "\"hidden: true }, x: { y\"");
    CHECK(g.installerTs.empty());
    CHECK(join(g.errors, "|").find("it can be readOnly, hidden or system") != std::string::npos);
}

// KOMPOU1172: Windows Installer creates the missing keys above a registry key with the permissions of that key.
TEST(registry_permissions_of_the_keys_above) {
    const std::string users = "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KRKW;;;BU)", readOnly = "D:(A;CI;KA;;;SY)(A;CI;KA;;;BA)(A;CI;KR;;;BU)";
    struct Key {
        std::string root, key, permissions;
    };
    // The messages of the warnings, one per line.
    std::string code = "KOMPOU1172";
    auto warnings = [&code](const std::vector<Key>& keys, const std::string& scope = "perMachine", const std::string& win64 = "true") {
        std::string registry;
        for (auto& k : keys)
            registry += std::string(registry.empty() ? "" : ", ") + "{ \"root\": \"" + k.root + "\", \"key\": \"" + replaceAll(k.key, "\\", "\\\\") +
                        "\", \"type\": \"createKey\"" + (k.permissions.empty() ? "" : ", \"permissions\": \"" + k.permissions + "\"") + " }";
        const bool perUser = scope == "perUser";
        auto l = lowerJson(R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "scope": ")" + scope + R"(",
              "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
          "directories": { "INSTALLFOLDER": { "parent": ")" + (perUser ? "LocalAppDataFolder" : "ProgramFiles64Folder") + R"(", "name": "Unit Test" } },
          "features": { "Main": {} },
          "components": { "Settings": { "directory": "INSTALLFOLDER", "feature": "Main", "win64": )" + win64 + R"(,
            "registry": [{ "root": "HKCU", "key": "Software\\Unit", "name": "x", "value": "1", "keyPath": true }, )" + registry + "] } } }");
        CHECK(l.ok);
        std::string out;
        for (auto& i : l.diags.items)
            if (i.code == code) out += i.message + "\n";
        return out;
    };
    const std::string app = "Software\\Me\\App";
    CHECK_EQ(warnings({{"HKLM", app, users}}),
             std::string("users may change 'Software\\Me\\App', and also 'Software\\Me' when Windows Installer has to create it\n"));
    CHECK_EQ(warnings({{"HKLM", app + "\\Settings", users}}),
             std::string("users may change 'Software\\Me\\App\\Settings', and also 'Software\\Me', 'Software\\Me\\App' when Windows Installer has "
                         "to create them\n"));
    // Enough: a descriptor on each key above, whatever the case of its name. A key above without one is not.
    CHECK_EQ(warnings({{"HKLM", "SOFTWARE\\me", readOnly}, {"HKLM", app, users}}), std::string());
    CHECK(!warnings({{"HKLM", "Software\\Me", ""}, {"HKLM", app, users}}).empty());
    CHECK_EQ(warnings({{"HKLM", "Software\\Me", readOnly}, {"HKLM", app + "\\Settings", users}}),
             std::string("users may change 'Software\\Me\\App\\Settings', and also 'Software\\Me\\App' when Windows Installer has to create it\n"));
    // Who may write: users in any way, but not administrators, SYSTEM and the accounts of services.
    for (auto* sddl : {"D:(A;CI;KA;;;WD)", "D:(A;CI;0x4;;;AU)", "D:(A;CI;WD;;;IU)", "D:(A;CI;GA;;;S-1-5-21-1-2-3-1001)", "D:P(A;CIIO;KW;;;BU)"})
        CHECK(!warnings({{"HKLM", app, sddl}}).empty());
    for (auto* sddl : {"D:(A;CI;KR;;;WD)", "D:P(A;CI;KA;;;SY)(A;CI;KA;;;BA)", "D:(A;CI;KA;;;LS)(A;CI;KA;;;NS)", "D:(D;CI;KA;;;BU)", "D:(A;CI;KA;;;CO)",
                       "D:(A;CI;KA;;;S-1-5-80-1-2-3-4-5)", "O:BA", "D:(A;CI;KA;;;[WHO])"})
        CHECK_EQ(warnings({{"HKLM", app, sddl}}), std::string());
    // The keys that Windows has; the keys of a user; HKMU and HKCR for the computer.
    for (auto* key : {"Software\\Me", "Software\\Microsoft\\Office\\Excel\\Addins\\Me", "System\\CurrentControlSet\\Services\\Me"})
        CHECK_EQ(warnings({{"HKLM", key, users}}), std::string());
    CHECK(!warnings({{"HKLM", "System\\CurrentControlSet\\Services\\Me\\Parameters", users}}).empty());
    CHECK_EQ(warnings({{"HKCU", app, users}}), std::string());
    CHECK(!warnings({{"HKMU", app, users}}).empty());
    CHECK(!warnings({{"HKMU", app, users}}, "perUserOrMachine").empty());
    CHECK_EQ(warnings({{"HKMU", app, users}}, "perUser"), std::string());
    CHECK_EQ(warnings({{"HKCR", "Me.App\\Settings", users}}),
             std::string("users may change 'Me.App\\Settings', and also 'Me.App' when Windows Installer has to create it\n"));
    CHECK_EQ(warnings({{"HKCR", "CLSID\\{2FA96AF0-60F3-47A9-9B86-62996CE2215B}", users}}), std::string());

    // KOMPOU1173: the keys of the companies that a new Windows has. A descriptor on the keys above is no way out there: they
    // are not the package's.
    code = "KOMPOU1173";
    const std::string addin = "Software\\Microsoft\\Office\\Excel\\Addins\\Me";
    CHECK_EQ(warnings({{"HKLM", addin, users}}), "users may change '" + addin + "', but the key of this company may not be your own\n");
    CHECK(!warnings({{"HKLM", "Software\\Microsoft\\Office", readOnly}, {"HKLM", addin, users}}).empty());
    for (std::string company : {"Microsoft", "MICROSOFT", "Intel", "Google"})
        for (std::string software : {"Software\\", "SOFTWARE\\WOW6432Node\\"})
            for (auto* below : {"", "\\Me", "\\Windows\\Me"})
                for (auto* win64 : {"true", "false"})
                    CHECK(!warnings({{"HKLM", software + company + below, users}}, "perMachine", win64).empty());
    CHECK(!warnings({{"HKMU", "Software\\Intel\\Me", users}}).empty());
    CHECK_EQ(warnings({{"HKMU", "Software\\Intel\\Me", users}}, "perUser"), std::string());
    // Other companies, also below or beside one of these; the keys of Windows that are no companies.
    for (auto* key : {"Software\\Me\\App", "Software\\Me\\Microsoft\\Office", "Software\\Microsoftish\\Me", "Software\\Intel Me", "Software\\WOW6432Node\\Me",
                      "System\\Microsoft\\Me"})
        CHECK_EQ(warnings({{"HKLM", key, users}}), std::string());
    for (auto* key : {"Classes", "Clients", "DefaultUserEnvironment", "ODBC", "OEM", "Partner", "Policies", "Policies\\Microsoft", "RegisteredApplications", "Setup"})
        for (std::string software : {"Software\\", "Software\\WOW6432Node\\"})
            CHECK_EQ(warnings({{"HKLM", software + key + "\\Me", users}}), std::string());
    CHECK_EQ(warnings({{"HKCR", "Microsoft\\Me", users}}), std::string());
    // Values without permissions are fine there.
    CHECK_EQ(warnings({{"HKLM", addin, ""}, {"HKLM", "Software\\Me", users}}), std::string());
    CHECK_EQ(warnings({{"HKLM", addin, readOnly}}), std::string());
    CHECK_EQ(warnings({{"HKCU", addin, users}}), std::string());
    CHECK_EQ(warnings({{"HKMU", addin, users}}, "perUser"), std::string());

    // KOMPOU1174: the keys of policies, which users may only read, in HKCU too. It comes instead of the other two warnings.
    const std::string policy = "Software\\Policies\\Me\\App";
    for (std::string key : {"Software\\Policies", "SOFTWARE\\policies\\Microsoft\\Windows", "Software\\Policies\\Google\\Chrome", "Software\\WOW6432Node\\Policies\\Me",
                            "Software\\Microsoft\\Windows\\CurrentVersion\\Policies", "Software\\Microsoft\\Windows\\CurrentVersion\\Policies\\System",
                            "Software\\WOW6432Node\\Microsoft\\Windows\\CurrentVersion\\Policies\\Explorer"})
        for (auto* root : {"HKLM", "HKCU", "HKMU"})
            for (auto* scope : {"perMachine", "perUser"}) {
                if (scope == std::string("perUser") && root == std::string("HKLM")) continue;
                code = "KOMPOU1174";
                CHECK_EQ(warnings({{root, key, users}}, scope), "users may change '" + key + "', where administrators set policies\n");
                for (auto* other : {"KOMPOU1172", "KOMPOU1173"}) {
                    code = other;
                    CHECK_EQ(warnings({{root, key, users}}, scope), std::string());
                }
            }
    code = "KOMPOU1174";
    // Once for a key, but for each root.
    CHECK_EQ(warnings({{"HKLM", policy, users}, {"HKLM", "SOFTWARE\\Policies\\ME\\App", users}}), "users may change '" + policy + "', where administrators set policies\n");
    CHECK_EQ(warnings({{"HKLM", policy, users}, {"HKCU", policy, users}}).size(), 2 * warnings({{"HKLM", policy, users}}).size());
    for (auto* key : {"Software\\PoliciesOfMe\\App", "Software\\Me\\Policies", "Software\\Microsoft\\Windows\\CurrentVersion\\Run", "System\\Policies\\Me"})
        CHECK_EQ(warnings({{"HKLM", key, users}}), std::string());
    CHECK_EQ(warnings({{"HKCR", "Software\\Policies\\Me", users}}), std::string());
    CHECK_EQ(warnings({{"HKLM", policy, readOnly}, {"HKCU", policy, ""}, {"HKLM", "Software\\Me", users}}), std::string());
}

// The value of a password field stays out of the log of the actions that use it, like that of a property listed in
// hiddenProperties.
TEST(password_fields_hide_action_data) {
    auto lowered = [](const std::string& password) {
        // A configuration edit with the value, and a custom action with it in its data.
        auto with = [](const std::string& json) {
            return replaceAll(json, R"("file": "hello.txt" })", R"("file": "hello.txt",
                "configEdits": [{ "id": "KeyEdit", "file": "[INSTALLFOLDER]app.json", "path": "/key", "value": "[ACCOUNTKEY]" }] })");
        };
        auto l = std::make_unique<Lowered>(lowerJson(with(definition("1.0.0", R"(,
            "ui": { "dialogs": "folder", "pages": { "Account": { "title": "Account", "controls": [
                { "type": "edit", "property": "ACCOUNTKEY", "label": "Key:", "password": )" + password + R"( } ] } } },
            "customActions": { "UseKey": { "code": "session.log('x');", "execute": "deferred", "data": "key=[ACCOUNTKEY]",
                "sequence": { "after": "InstallFiles" } } })")),
                                          (std::filesystem::u8path(fixtures()) / "hello.txt").u8string()));  // for the host DLL
        for (auto& i : l->diags.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(i).c_str());
        return l;
    };
    auto type = [](msi::LowerResult& l, const std::string& action) {
        auto& t = l.db.table("CustomAction");
        for (auto& row : t.rows)
            if (auto* id = std::get_if<std::string>(&row[0]); id && *id == action)
                return int(std::get<int>(row[1]));
        return -1;
    };
    // The actions of the edit (Kompou_KeyEdit...) that the CA host runs: all of them hide their data, or none.
    auto edits = [](msi::LowerResult& l, bool hidden) {
        int n = 0;
        for (auto& row : l.db.table("CustomAction").rows)
            if (startsWith(std::get<std::string>(row[0]), "Kompou_KeyEdit") && msi::cellToString(row[3]) == "RunNative") {
                CHECK(((std::get<int>(row[1]) & 8192) != 0) == hidden);
                ++n;
            }
        return n;
    };
    const int hideTarget = 8192;
    auto secret = lowered("true"), plain = lowered("false");
    CHECK(type(secret->result, "UseKey") > 0 && (type(secret->result, "UseKey") & hideTarget));
    CHECK(type(secret->result, "UseKey_Schedule") > 0 && (type(secret->result, "UseKey_Schedule") & hideTarget));
    CHECK(edits(secret->result, true) > 0 && edits(plain->result, false) > 0);
    CHECK(type(plain->result, "UseKey") > 0 && !(type(plain->result, "UseKey") & hideTarget));
}

TEST(work_folders_are_new) {
    std::filesystem::path first;
    {
        PrivateFolder a("unit"), b("unit");
        first = a.path;
        CHECK(a.path != b.path);
        CHECK(std::filesystem::is_directory(a.path) && std::filesystem::is_empty(a.path));
#if !defined(_WIN32)
        CHECK((std::filesystem::status(a.path).permissions() & std::filesystem::perms::all) == std::filesystem::perms::owner_all);
#endif
    }
    CHECK(!std::filesystem::exists(first));
}

// The search for esbuild ends at the project's folder: what is above it may be another user's.
TEST(folders_of_a_project) {
    namespace fs = std::filesystem;
    PrivateFolder work("unit");
    const auto top = fs::canonical(work.path);
    auto make = [&](const char* folder) {
        fs::create_directories(top / folder);
        return top / folder;
    };
    using Folders = std::vector<fs::path>;
    // The nearest .git, a folder or a file; the package.json below it (a workspace of npm) does not end the search.
    const auto repo = make("repo"), app = make("repo/apps/app"), installer = make("repo/apps/app/installer");
    fs::create_directory(repo / ".git");
    writeBytes(app / "package.json", "{}");
    CHECK(projectFolders(installer) == (Folders{installer, app, repo / "apps", repo}));
    CHECK(projectFolders(installer / "") == projectFolders(installer));
    CHECK(projectFolders(installer / ".." / "." / "installer") == projectFolders(installer));
    CHECK(projectFolders(repo) == Folders{repo});
    writeBytes(app / ".git", "gitdir: ../elsewhere\n");
    CHECK(projectFolders(installer) == (Folders{installer, app}));
    CHECK(projectFolders({}).empty());
#if !defined(_WIN32)
    // A folder like /tmp: neither it nor what is above it, whatever they hold.
    const auto shared = make("shared"), plain = make("shared/plain/installer"), npm = make("shared/npm/a/b");
    fs::create_directory(top / ".git");
    fs::create_directory(shared / ".git");
    writeBytes(shared / "package.json", "{}");
    CHECK(projectFolders(plain) == (Folders{plain, shared / "plain", shared}));
    fs::permissions(shared, fs::perms::all | fs::perms::sticky_bit);
    CHECK(projectFolders(plain) == Folders{plain});
    CHECK(projectFolders(shared).empty());
    // Without a .git, the nearest package.json.
    writeBytes(shared / "npm" / "package.json", "{}");
    CHECK(projectFolders(npm) == (Folders{npm, shared / "npm" / "a", shared / "npm"}));
    writeBytes(shared / "npm" / "a" / "package.json", "{}");
    CHECK(projectFolders(npm) == (Folders{npm, shared / "npm" / "a"}));
#endif
}

// Programs are looked for in the folders of PATH, not in the current folder.
TEST(programs_come_from_path) {
    auto dir = scratch("path");
    const std::string name = kWindows ? "kompou-unit-tool.exe" : "kompou-unit-tool";
    for (auto* folder : {"current", "tools"}) {
        writeBytes(dir / folder / name, "x");
        std::filesystem::permissions(dir / folder / name, std::filesystem::perms::owner_all);
    }
    auto savedPath = environmentVariable("PATH");
    auto savedFolder = std::filesystem::current_path();
    auto setPath = [](const std::string& value) {
#if defined(_WIN32)
        _wputenv_s(L"PATH", widen(value).c_str());
#else
        setenv("PATH", value.c_str(), 1);
#endif
    };
    const std::string sep = kWindows ? ";" : ":", tools = (dir / "tools").u8string();
    std::filesystem::current_path(dir / "current");
    for (std::string entry : {"", ".", "../current"}) {
        setPath(entry + sep + (dir / "none").u8string() + sep + entry);
        CHECK_EQ(findOnPath(name), std::string());
        setPath(entry + sep + tools);
        auto found = findOnPath(name);
        CHECK(!found.empty() && std::filesystem::u8path(found).parent_path() == dir / "tools");
    }
    std::filesystem::current_path(savedFolder);
    setPath(savedPath);
}

TEST(paths_below_a_folder) {
    for (bool windows : {false, true}) {
        for (auto* path : {"a", "files/INSTALLFOLDER/a.txt", ".hidden", "a b/c..d", "a.", "\xE6\x97\xA5\xE6\x9C\xAC"}) CHECK(isPathBelow(path, windows));
        for (auto* path : {"", ".", "..", "/a", "a/", "a//b", "a/../b", "a/./b", "../a", "//server/share"}) CHECK(!isPathBelow(path, windows));
        for (auto* path : {"..\\a", "a\\b", "C:", "C:/a", "a:b", "...", ".. ", "a/ /b"}) CHECK(isPathBelow(path, windows) == !windows);
        // The devices of Windows, in any folder and with any extension.
        for (auto* path : {"NUL", "nul", "a/con.txt", "Aux.tar.gz", "prn ", "COM1", "lpt9.log", "com\xC2\xB9", "CONIN$", "nul/a"})
            CHECK(isPathBelow(path, windows) == !windows);
        for (auto* path : {"null", "console.txt", "COM", "COM0", "COM10", "com1a", "a.nul", "auxiliary"}) CHECK(isPathBelow(path, windows));
    }
}

TEST(typescript_of_a_definition) {
    using ts::Js;
    CHECK_EQ(ts::q("a\"b\\\n\x01\xE6\x97\xA5"), std::string("\"a\\\"b\\\\\\n\\x01\xE6\x97\xA5\""));
    CHECK_EQ(ts::jsKey("a_$1"), std::string("a_$1"));
    CHECK_EQ(ts::jsKey("__proto__"), std::string("[\"__proto__\"]"));
    for (auto* key : {"1a", "a-b", "a b", ""}) CHECK_EQ(ts::jsKey(key), "\"" + std::string(key) + "\"");
    auto js = Js::object();
    js.set("a", Js::number(1));
    js.set("b-c", Js::array()).push(Js::boolean(true));
    CHECK_EQ(ts::renderJs(js, 0, 0), std::string("{ a: 1, \"b-c\": [true] }"));
    CHECK_EQ(ts::renderJs(js, 2, 100), std::string("{\n    a: 1,\n    \"b-c\": [true],\n  }"));  // too long for the line
    CHECK_EQ(ts::renderJs(Js::object(true), 0, 0), std::string("{}"));
    // A comment has a line for each LF; what else ends a line in JavaScript does not end it.
    auto commented = Js::object();
    commented.set("a", Js::null(), "one\ntwo\rthree\xE2\x80\xA8" "four");
    CHECK_EQ(ts::renderJs(commented, 0, 0), std::string("{\n  // one\n  // two three four\n  a: null,\n}"));
}

TEST(names_of_a_package_in_the_terminal) {
    CHECK_EQ(printable("a\x1B[31mb\n\x7F\t"), std::string("a\\u001b[31mb\\u000a\\u007f\\u0009"));
    CHECK_EQ(printable("a\nb\r\nc\td\re", true), std::string("a\nb\r\nc\td\\u000de"));
    CHECK_EQ(printable("\xC2\x9B" "31m\xC2\xA0\xE6\x97\xA5\xC2"), std::string("\\u009b31m\xC2\xA0\xE6\x97\xA5\xC2"));  // U+009B, then U+00A0
    Diagnostic d{Severity::Error, "KOMPOU8004", "a\x1B]0;title\x07", "message\x1B[2J", "one\ntwo"};
    CHECK_EQ(formatDiagnostic(d), std::string("error KOMPOU8004 at a\\u001b]0;title\\u0007: message\\u001b[2J\n  fix: one\n       two"));

    msi::Snapshot a, b;
    msi::SnapshotTable t;
    t.columns = {"Property", "Value\x1B[1m"};
    t.types = {"s72", "l0"};
    t.isKey = {true, false};
    auto text = [](const std::string& s) { return msi::SnapshotCell{msi::SnapshotCell::Kind::String, s, {}}; };
    t.rows["Same\x1B[2K"] = {text("Same\x1B[2K"), text("1")};
    t.rows["Old\x1B[2K"] = {text("Old\x1B[2K"), text("\xC2\x9B")};
    a.tables["Property"] = t;
    t.rows.erase("Old\x1B[2K");
    t.rows["Same\x1B[2K"][1] = text("2");
    t.rows["New\nno differences"] = {text("New\nno differences"), text("3")};
    b.tables["Property"] = t;
    b.tables["Table\x1B[2K"] = t;
    a.summary = {{"Title", "\"\xC2\x9B\""}};
    for (auto& diff : {msi::diffSnapshots(a, b), msi::diffSnapshots(b, a)}) {
        CHECK(diff.changes >= 5);
        CHECK(diff.text.find('\x1B') == std::string::npos && diff.text.find("\xC2\x9B") == std::string::npos);
        CHECK(diff.text.find("\nno differences") == std::string::npos);
        CHECK(diff.text.find("Same\\u001b[2K") != std::string::npos);
    }
}

/// Sets a cell of the row with this key.
void setCell(msi::LowerResult& l, const std::string& table, const std::string& key, const std::string& column, const std::string& value) {
    auto& t = l.db.tables.at(table);
    auto k = size_t(t.def.columnIndex(t.def.columns[0].name)), c = size_t(t.def.columnIndex(column));
    bool found = false;
    for (auto& r : t.rows)
        if (msi::cellToString(r[k]) == key) {
            r[c] = value;
            found = true;
        }
    CHECK(found);
}

// `kompou inspect` of a package that somebody else made: what of this computer goes into the report.
TEST(inspect_keeps_to_the_package) {
#if defined(_WIN32)
    _putenv_s("KOMPOU_UNIT_TOKEN", "token-of-this-job");
#else
    setenv("KOMPOU_UNIT_TOKEN", "token-of-this-job", 1);
#endif
    auto dir = scratch("inspect-stays");
    auto package = dir / "package" / "unit.msi";
    writeBytes(dir / "outside.cab", "x");
    writeBytes(dir / "package" / "beside.cab", "x");
    auto report = [&](const std::string& cabinet) {
        if (!buildChangedMsi(definition("1.0.0", R"(, "properties": { "SEEN": "x" })"), package, [&](msi::LowerResult& l) {
                setCell(l, "Media", "1", "Cabinet", cabinet);
                auto& registry = l.db.tables.at("Registry");
                registry.rows.at(0)[size_t(registry.def.columnIndex("Value"))] = std::string("[%KOMPOU_UNIT_TOKEN]");
            }))
            return std::string();
        return msi::inspectPackageJson(package.u8string());
    };
    auto present = [](const std::string& json) { return replaceAll(json, " ", "").find("\"present\":true") != std::string::npos; };
    auto beside = report("beside.cab");
    CHECK(present(beside));
    CHECK(beside.find("token-of-this-job") == std::string::npos);
    CHECK(beside.find("[%KOMPOU_UNIT_TOKEN]") != std::string::npos);
    CHECK(!present(report("../outside.cab")));
    CHECK(!present(report("..\\outside.cab")));
    CHECK(!present(report((dir / "outside.cab").u8string())));
    std::error_code ec;
    std::filesystem::create_symlink(dir / "outside.cab", dir / "package" / "link.cab", ec);
    if (!ec) CHECK(!present(report("link.cab")));  // Windows needs a right for symbolic links
}

/// The files below `dir`, but for the package and what is in `out`.
std::set<std::string> filesOutside(const std::filesystem::path& dir, const std::filesystem::path& out) {
    std::set<std::string> found;
    for (auto& e : std::filesystem::recursive_directory_iterator(dir)) {
        auto path = e.path().lexically_relative(dir).generic_u8string();
        if (!e.is_directory() && !startsWith(path, out.lexically_relative(dir).generic_u8string() + "/") && !endsWith(path, ".msi")) found.insert(path);
    }
    return found;
}

// A package of anyone writes nothing outside of the output folder, whatever its files, folders and cabinet are called.
TEST(msi_import_stays_in_its_folder) {
    auto dir = scratch("import-msi-stays");
    auto out = dir / "a" / "b" / "c";
    auto refused = [&](const char* name, const std::function<void(msi::LowerResult&)>& change) {
        auto r = importChangedMsi(definition("1.0.0"), dir / "unit.msi", out, change);
        bool good = !r.ok && hasCode(r.diags, "KOMPOU8004") && filesOutside(dir, out).empty() && !std::filesystem::exists(out);
        if (!good) {
            std::fprintf(stderr, "  %s\n", name);
            for (auto& i : r.diags.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(i).c_str());
            for (auto& f : filesOutside(dir, out)) std::fprintf(stderr, "  written: %s\n", f.c_str());
        }
        std::error_code ec;
        std::filesystem::remove_all(dir / "a", ec);
        return good;
    };
    auto file = [](const std::string& name) { return [name](msi::LowerResult& l) { setCell(l, "File", "App", "FileName", name); }; };
    CHECK(refused("file", file("HELLO.TXT|../../../evil.txt")));
    CHECK(refused("file without a short name", file("../../../../evil.txt")));
    CHECK(refused("no file name", file("HELLO.TXT|..")));
    CHECK(refused("folder", [](msi::LowerResult& l) {
        const std::string id = "../../../folder";
        setCell(l, "Directory", "INSTALLFOLDER", "Directory", id);
        for (auto* component : {"App", "Reg"}) setCell(l, "Component", component, "Directory_", id);
    }));
    // On Windows a "\" is a separator too; elsewhere it is a character of the name.
    if (kWindows) {
        CHECK(refused("file with \\", file("HELLO.TXT|..\\..\\..\\evil.txt")));
        CHECK(refused("file with a drive", file("HELLO.TXT|C:evil.txt")));
    } else {
        auto r = importChangedMsi(definition("1.0.0"), dir / "unit.msi", out, file("HELLO.TXT|..\\..\\..\\evil.txt"));
        CHECK(r.ok && std::filesystem::exists(out / "files" / "INSTALLFOLDER" / "..\\..\\..\\evil.txt"));
        CHECK(filesOutside(dir, out).empty());
    }
}

// `kompou preview` names its files after the dialogs of the package: none is written outside of the output folder either.
TEST(preview_stays_in_its_folder) {
    auto dir = scratch("preview-stays");
    auto out = dir / "a" / "b" / "out";
    auto package = dir / "unit.msi";
    // The code of the error for a package with a dialog of this name, or "".
    auto preview = [&](const std::string& name) -> std::string {
        std::error_code ec;
        std::filesystem::remove_all(dir / "a", ec);
        if (!buildChangedMsi(definition("1.0.0"), package, [&](msi::LowerResult& l) {
                for (auto& n : {std::string("FirstDlg"), name})
                    l.db.table("Dialog").add({{"Dialog", n}, {"HCentering", 50}, {"VCentering", 50}, {"Width", 100}, {"Height", 50},
                                              {"Attributes", 3}, {"Title", std::string("Unit")}, {"Control_First", std::string("OK")}});
            }))
            return "<not built>";
        try {
            msi::writePreviews(out.u8string(), "unit.msi", "install", msi::renderDialogPreviews(package.u8string(), {}));
        } catch (const FatalError& e) {
            return e.diag.code;
        }
        return {};
    };
    CHECK_EQ(preview("Second.Dlg_2"), std::string());
    for (auto* file : {"FirstDlg.svg", "Second.Dlg_2.svg", "index.html"}) CHECK(std::filesystem::is_regular_file(out / file));
    CHECK(filesOutside(dir, out).empty());
    // Nothing is written at all, not even the dialogs before it.
    for (std::string name : {"../../evil", "..\\..\\evil", "C:evil", "/evil", "folder/evil", "..", "http:/example.com/evil"}) {
        CHECK_EQ(preview(name), std::string("KOMPOU7004"));
        CHECK(!std::filesystem::exists(dir / "a"));
    }
    // A file that cannot be written is reported.
    writeBytes(dir / "file", "not a folder");
    bool reported = false;
    try {
        msi::writePreviews((dir / "file").u8string(), "unit.msi", "install", {{"FirstDlg", "<svg/>"}});
    } catch (const FatalError& e) {
        reported = e.diag.code == "KOMPOU7004";
    }
    CHECK(reported);
    CHECK_EQ(readBytes(dir / "file"), std::string("not a folder"));
}

// Packages of a few KB that stand for gigabytes, or for more steps than the stack has room for.
TEST(small_packages_with_huge_contents) {
    auto dir = scratch("huge-contents");
    auto package = dir / "unit.msi";
    // Each action doubles the property.
    CHECK(buildChangedMsi(definition("1.0.0"), package, [](msi::LowerResult& l) {
        for (int i = 0; i <= 60; ++i) {
            auto action = "Double" + std::to_string(i);
            l.db.table("CustomAction").add({{"Action", action}, {"Type", 51}, {"Source", std::string("PX")},
                                            {"Target", std::string(i ? "[PX][PX]" : "\xC3\xA9x")}});
            l.db.table("InstallExecuteSequence").add({{"Action", action}, {"Sequence", i + 1}});
        }
    }));
    auto report = msi::inspectPackageJson(package.u8string());
    CHECK(report.size() < 20 * 1024 * 1024);
    CHECK(report.find("[...]") != std::string::npos);

    // Folders in folders, deeper than a call for each would allow.
    const int depth = 60000;
    auto chain = importChangedMsi(definition("1.0.0"), package, dir / "chain", [&](msi::LowerResult& l) {
        std::string parent = "INSTALLFOLDER";
        for (int i = 0; i < depth; ++i) {
            auto id = "D" + std::to_string(i);
            l.db.table("Directory").add({{"Directory", id}, {"Directory_Parent", parent}, {"DefaultDir", std::string("d")}});
            parent = id;
        }
    });
    CHECK(chain.ok && chain.report.directories == size_t(depth) + 1);

    // More text than the limit; the default one is far above what a package has.
    msi::DumpOptions small;
    small.maxText = 1000;
    std::string code;
    try {
        msi::readSnapshot(package.u8string(), small);
    } catch (const FatalError& e) {
        code = e.diag.code;
    }
    CHECK_EQ(code, std::string("KOMPOU3003"));

    // Files that are much larger than the package.
    for (std::string layout : {"embedded", "external", "uncompressed"}) {
        CHECK(buildChangedMsi(definition("1.0.0", R"(, "media": { "layout": ")" + layout + "\" }"), package, [&](msi::LowerResult& l) {
            for (auto& c : l.cabinets)
                if (layout == "external") msi::buildCabinet((dir / c.name).u8string(), c.entries, "mszip");
        }));
        for (bool allowed : {true, false}) {
            Diagnostics d;
            msi::ImportReport r;
            msi::ImportOptions opt;
            opt.msiPath = package.u8string();
            opt.outPath = (dir / "files" / layout / (allowed ? "all" : "none") / "installer.ts").u8string();
            if (!allowed) opt.maxFiles = opt.maxGrowth = 0;
            CHECK(msi::importPackage(opt, r, d));
            bool said = std::any_of(d.items.begin(), d.items.end(), [](auto& i) {
                return i.code == "KOMPOU8003" && i.message.find("far larger") != std::string::npos;
            });
            if (layout == "uncompressed") continue;  // its files are not here
            CHECK_EQ(r.missingFiles, size_t(allowed ? 0 : 1));
            CHECK_EQ(said, !allowed);
        }
    }
}

// Links beside the package, or in the output folder, can have come in the same archive.
TEST(msi_import_does_not_follow_links) {
    auto dir = scratch("import-msi-links");
    auto package = dir / "package" / "unit.msi";
    auto out = dir / "out";
    writeBytes(dir / "private" / "secret.txt", "my secret");
    std::error_code ec;
    std::filesystem::create_directories(package.parent_path());
    std::filesystem::create_symlink(dir / "private" / "secret.txt", package.parent_path() / "link.txt", ec);
    if (ec) return;  // Windows without the right to make links
    std::filesystem::create_directory_symlink(dir / "private", package.parent_path() / "folder", ec);
    auto uncompressed = definition("1.0.0", R"(, "media": { "layout": "uncompressed" })");
    for (std::string source : {"link.txt", "folder"}) {
        auto r = importChangedMsi(uncompressed, package, out, [&](msi::LowerResult& l) {
            setCell(l, "Directory", "INSTALLFOLDER", "DefaultDir", source == "folder" ? "UNIT|Unit:folder" : ".");
            setCell(l, "File", "App", "FileName", source == "folder" ? "secret.txt" : source);
        });
        CHECK(r.ok && r.report.missingFiles == 1);
        for (auto& e : std::filesystem::recursive_directory_iterator(out)) CHECK(!e.is_regular_file() || e.path().filename() == "installer.ts");
        std::filesystem::remove_all(out, ec);
    }
    // The output: a folder on the way, the work folder, and the definition itself (a link that leads nowhere).
    for (std::string name : {"files", ".kompou-import", "installer.ts"}) {
        std::filesystem::create_directories(out);
        if (name == "installer.ts") std::filesystem::create_symlink(dir / "private" / "new.ts", out / name);
        else std::filesystem::create_directory_symlink(dir / "private", out / name);
        auto r = importChangedMsi(definition("1.0.0"), package, out, [](msi::LowerResult&) {});
        CHECK(!r.ok && hasCode(r.diags, "KOMPOU8004"));
        CHECK_EQ(size_t(std::distance(std::filesystem::directory_iterator(dir / "private"), {})), size_t(1));
        CHECK_EQ(readBytes(dir / "private" / "secret.txt"), std::string("my secret"));
        std::filesystem::remove_all(out, ec);
    }
    // The same for the files of `kompou preview`.
    std::filesystem::create_directories(out);
    std::filesystem::create_symlink(dir / "private" / "secret.txt", out / "FirstDlg.svg");
    std::string code;
    try {
        msi::writePreviews(out.u8string(), "unit.msi", "install", {{"FirstDlg", "<svg/>"}});
    } catch (const FatalError& e) {
        code = e.diag.code;
    }
    CHECK_EQ(code, std::string("KOMPOU7004"));
    CHECK_EQ(readBytes(dir / "private" / "secret.txt"), std::string("my secret"));
}

// Nor does it bring in files of this computer that are not in its folder: they would be among those of the definition.
TEST(msi_import_reads_its_folder_only) {
    auto dir = scratch("import-msi-reads");
    writeBytes(dir / "private" / "secret.txt", "my secret");
    auto package = dir / "package" / "unit.msi";
    auto out = dir / "out";
    auto imported = [&](const std::string& layout, const std::function<void(msi::LowerResult&)>& change) {
        std::error_code ec;
        std::filesystem::remove_all(out, ec);
        return importChangedMsi(definition("1.0.0", R"(, "media": { "layout": ")" + layout + "\" }"), package, out, change);
    };
    auto unread = [&](const MsiImport& r) {
        bool said = std::any_of(r.diags.items.begin(), r.diags.items.end(), [](auto& i) {
            return i.code == "KOMPOU8003" && i.message.find("outside of the folder of the package") != std::string::npos;
        });
        bool copied = false;
        for (auto& e : std::filesystem::recursive_directory_iterator(out)) copied = copied || (e.is_regular_file() && e.path().filename() != "installer.ts");
        return r.ok && said && !copied && r.report.missingFiles == 1;
    };
    // Uncompressed: the path is made of the names of the folders and of the file (the short ones, or the long ones).
    auto folder = [](const std::string& name) { return [name](msi::LowerResult& l) { setCell(l, "Directory", "INSTALLFOLDER", "DefaultDir", name); }; };
    for (std::string up : {"../../private", "..\\..\\private"}) {
        CHECK(unread(imported("uncompressed", [&](msi::LowerResult& l) {
            folder("UNIT|Unit:" + up)(l);
            setCell(l, "File", "App", "FileName", "secret.txt");
        })));
    }
    // A cabinet next to the package: with a path to another one.
    std::string cabinet;
    auto good = imported("external", [&](msi::LowerResult& l) {
        cabinet = l.cabinets.at(0).name;
        msi::buildCabinet((dir / "private" / "other.cab").u8string(), l.cabinets[0].entries, "mszip");
        std::filesystem::create_directories(package.parent_path());
        std::filesystem::copy_file(dir / "private" / "other.cab", package.parent_path() / cabinet);
    });
    CHECK(good.ok && good.report.missingFiles == 0);
    CHECK(std::filesystem::exists(out / "files" / "INSTALLFOLDER" / "hello.txt"));
    const auto other = replaceAll((dir / "private" / "other.cab").u8string(), "\\", "/");
    for (std::string name : {std::string("../private/other.cab"), std::string("..\\private\\other.cab"), other})
        CHECK(unread(imported("external", [&](msi::LowerResult& l) { setCell(l, "Media", "1", "Cabinet", name); })));
    // The files that are below the folder of the package come along.
    auto loose = imported("uncompressed", [&](msi::LowerResult& l) {
        for (auto& f : l.layoutFiles) writeBytes(package.parent_path() / std::filesystem::u8path(replaceAll(f.relativePath, "\\", "/")), "loose");
    });
    CHECK(loose.ok && loose.report.missingFiles == 0);
    CHECK_EQ(readBytes(out / "files" / "INSTALLFOLDER" / "hello.txt"), std::string("loose"));
}

// ---------------------------------------------------------------------------
// Linux packages (src/linuxpkg): the folders and the checks of --target deb

struct LinuxChecked {
    bool ok = false;
    Diagnostics diags;
    ir::Package pkg;
    linuxpkg::Layout layout;
};

LinuxChecked linuxCheck(const std::string& json, const std::string& target = "deb") {
    LinuxChecked c;
    if (!ir::packageFromJson(json, fixtures(), c.pkg, c.diags)) return c;
    c.ok = linuxpkg::check(c.pkg, target, c.layout, c.diags);
    return c;
}

const char* const kLinuxNames = R"("packageName": "unit-app", "maintainer": "Unit <unit@example.com>")";

/// A file in /opt/unit-app; `linux`, `component`, `product` and `more` (top-level keys) are added.
std::string linuxDefinition(const std::string& linux = kLinuxNames, const std::string& component = {}, const std::string& product = {},
                            const std::string& more = {}) {
    return R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}")" + product + R"( },
      "directories": { "APP": { "parent": "LinuxOptFolder", "name": "unit-app" } },
      "features": { "Main": { "title": "Main" } },
      "components": { "Bin": { "directory": "APP", "feature": "Main", "file": "hello.txt")" + component + R"( } },
      "linux": { )" + linux + " }" + more + "}";
}

TEST(linux_names_and_versions) {
    for (auto good : {"ab", "example-synth", "lib3ds", "g++", "0ad", "a.b"}) CHECK(linuxpkg::isPackageName(good));
    for (auto bad : {"", "a", "Example", "-a", "a_b", "a b", "a/b", "\xE6\x97\xA5\xE6\x9C\xAC"}) CHECK(!linuxpkg::isPackageName(bad));
    for (auto good : {"1", "1.2.3", "2.0.0~beta1", "1.0+git5"}) CHECK(linuxpkg::isVersion(good));
    for (auto bad : {"", "v1", "1.0-1", "1:2", "1 0", "1.0\n"}) CHECK(!linuxpkg::isVersion(bad));
    for (auto good : {"libc6", "libc6 (>= 2.35)", "libgtk-3-0t64 (>= 3.24) | libgtk-3-0", "python3:any (>= 3.9)", "a1 (= 1:2.3-4ubuntu1)", "x1(<<2)"})
        CHECK(linuxpkg::isDebRelation(good));
    for (auto bad : {"", "libc6, libm", "libc6 >= 2", "libc6 (2.35)", "libc6 (>= )", "libc6 (>= 2", "a1 |", "libc6\nX: y", "a1 (>= 1\n)", "a1:"})
        CHECK(!linuxpkg::isDebRelation(bad));
    for (auto good : {"/usr/bin/x", "/opt"}) CHECK(linuxpkg::isInstallPath(good));
    for (auto bad : {"", "/", "usr/bin", "/usr/", "/usr//x", "/usr/../x", "/usr/./x", "/a\nb"}) CHECK(!linuxpkg::isInstallPath(bad));
}

TEST(linux_rpm_relations) {
    auto read = [](const std::string& s) {
        auto r = linuxpkg::parseRpmRelation(s);
        return r ? r->name + "|" + r->compare + "|" + r->version : "no";
    };
    CHECK_EQ(read("gtk3"), std::string("gtk3||"));
    CHECK_EQ(read("gtk3 >= 1:3.24-2~rc1^git"), std::string("gtk3|>=|1:3.24-2~rc1^git"));
    CHECK_EQ(read("a = 1"), std::string("a|=|1"));
    for (auto alone : {"/usr/bin/python3", "libasound.so.2()(64bit)", "libc.so.6(GLIBC_2.34)(64bit)", "pkgconfig(x)", "_x", "(a or b)", "((a and b) or c >= 1)"})
        CHECK_EQ(read(alone), std::string(alone) + "||");
    for (auto bad : {"", " a", "a ", "a >=", "a >= x", "a == 1", "a (>= 1)", "a, b", "a>=1", "a b", "a | b", "a\nb", "(a or b", "(a)", "(a or b) c", "(a b))", "-a"})
        CHECK_EQ(read(bad), std::string("no"));
    // The section: the license is required, and each target checks its own.
    const std::string names = kLinuxNames;
    auto code = [&](const std::string& rpm, const char* target = "rpm") {
        auto c = linuxCheck(linuxDefinition(names + ", \"rpm\": {" + rpm + "}"), target);
        return c.diags.items.empty() ? std::string() : c.diags.items[0].code;
    };
    CHECK_EQ(code(R"("license": "MIT")"), std::string());
    CHECK_EQ(code(""), std::string("KOMPOU1817"));
    CHECK_EQ(code("", "deb"), std::string());
    CHECK_EQ(code(R"("license": "MIT\nx")"), std::string("KOMPOU1816"));
    for (auto key : {"requires", "recommends", "conflicts", "obsoletes"})
        CHECK_EQ(code(R"("license": "MIT", ")" + std::string(key) + R"json(": ["libc6 (>= 2)"])json"), std::string("KOMPOU1812"));
    CHECK_EQ(code(R"json("license": "MIT", "requires": ["(a or b)"])json"), std::string());
    CHECK_EQ(code(R"json("license": "MIT", "obsoletes": ["(a or b)"])json"), std::string("KOMPOU1812"));
}

TEST(linux_folders_and_paths) {
    auto c = linuxCheck(linuxDefinition());
    CHECK(c.ok);
    CHECK_EQ(c.diags.items.size(), size_t(0));
    CHECK_EQ(c.layout.paths["APP"], std::string("/opt/unit-app"));
    CHECK_EQ(c.layout.files, size_t(1));
    CHECK(linuxpkg::findLinuxFolder("ProgramFiles64Folder") == nullptr);
    CHECK_EQ(std::string(linuxpkg::findLinuxFolder("LinuxSystemdSystemFolder")->path), std::string("/usr/lib/systemd/system"));
    // Folders of the other systems, here and there.
    for (auto folder : {"ProgramFiles64Folder", "MacLibraryFolder"}) {
        auto other = linuxCheck(replaceAll(linuxDefinition(), "LinuxOptFolder", folder));
        CHECK(!other.ok && hasCode(other.diags, "KOMPOU1804"));
        CHECK(hasCode(linuxCheck(linuxDefinition(kLinuxNames, R"(, "createFolders": [")" + std::string(folder) + "\"]")).diags, "KOMPOU1804"));
    }
    CHECK(hasCode(macCheck(replaceAll(macDefinition(macComponents("")), "MacVST3Folder", "LinuxVST3Folder")).diags, "KOMPOU1704"));
    // The rules that every target has.
    CHECK(hasCode(linuxCheck(replaceAll(linuxDefinition(), "LinuxOptFolder", "Nowhere")).diags, "KOMPOU1013"));
    CHECK(hasCode(linuxCheck(replaceAll(linuxDefinition(), "\"LinuxOptFolder\"", "\"APP\"")).diags, "KOMPOU1014"));
    CHECK(hasCode(linuxCheck(replaceAll(linuxDefinition(), "\"name\": \"unit-app\"", "\"name\": \"a/b\"")).diags, "KOMPOU1015"));
    CHECK(hasCode(linuxCheck(replaceAll(linuxDefinition(), "\"APP\": {", "\"LinuxEtcFolder\": {")).diags, "KOMPOU1011"));
    CHECK(hasCode(linuxCheck(replaceAll(linuxDefinition(), "hello.txt", "gone.txt")).diags, "KOMPOU1043"));
}

TEST(linux_section) {
    auto code = [](const std::string& linux) {
        auto c = linuxCheck(linuxDefinition(linux));
        return c.diags.items.empty() ? std::string() : c.diags.items[0].code;
    };
    const std::string maintainer = R"("maintainer": "Unit <unit@example.com>")", names = kLinuxNames;
    CHECK_EQ(code(maintainer), std::string("KOMPOU1800"));
    CHECK_EQ(code(R"("packageName": "Unit App", )" + maintainer), std::string("KOMPOU1801"));
    CHECK_EQ(code(names + R"(, "version": "1.0-1")"), std::string("KOMPOU1802"));
    for (auto good : {R"("epoch": 0, "revision": "")", R"("epoch": 2147483647, "revision": "2~x+1.a")"}) CHECK_EQ(code(names + ", " + good), std::string());
    for (auto bad : {R"("epoch": -1)", R"("epoch": 2147483648)", R"("epoch": 4294967297)", R"("revision": "1-2")", R"("revision": "1:2")", R"("revision": "el9_4")", R"("revision": "2\nDepends: x")"})
        CHECK_EQ(code(names + ", " + bad), std::string("KOMPOU1819"));
    CHECK_EQ(code(names + R"(, "epoch": "1")"), std::string("KOMPOU0104"));
    for (auto bad : {"", "60", "00600", "0680", "u+s", "0o600", " 600"}) CHECK_EQ(code(names + R"(, "modes": { "/opt/unit-app/hello.txt": ")" + bad + "\" }"), std::string("KOMPOU1820"));
    CHECK_EQ(code(names + R"(, "modes": { "/opt/unit-app/hello.txt": 600 })"), std::string("KOMPOU0104"));
    CHECK(linuxpkg::isRevision("4.el9_4^x", "rpm") && !linuxpkg::isRevision("4 5", "rpm"));
    CHECK_EQ(code(R"("packageName": "unit-app")"), std::string("KOMPOU1803"));
    for (auto bad : {"Unit", "unit@example.com", "Unit <>", "<unit@example.com>", "Unit <a@b> x", R"(Unit <a@b>\nDepends: x)"})
        CHECK_EQ(code(R"("packageName": "unit-app", "maintainer": ")" + std::string(bad) + "\""), std::string("KOMPOU1803"));
    CHECK_EQ(code(names + R"(, "summary": "a\nDepends: x")"), std::string("KOMPOU1816"));
    CHECK_EQ(code(names + R"(, "homepage": "a\nb")"), std::string("KOMPOU1816"));
    CHECK_EQ(code(names + R"(, "deb": { "section": "Sound\n" })"), std::string("KOMPOU1816"));
    CHECK_EQ(code(names + R"(, "deb": { "depends": ["libc6, libm"] })"), std::string("KOMPOU1812"));
    CHECK_EQ(code(names + R"(, "links": { "usr/bin/x": "/opt/unit-app/hello.txt" })"), std::string("KOMPOU1810"));
    CHECK_EQ(code(names + R"(, "preinstall": "gone.sh")"), std::string("KOMPOU1808"));
    CHECK_EQ(code(names + R"(, "postremove": "hello.txt")"), std::string("KOMPOU1809"));
    CHECK_EQ(code(names + R"(, "services": {})"), std::string("KOMPOU0102"));
    CHECK(hasCode(linuxCheck(linuxDefinition(kLinuxNames, "", R"(, "scope": "perUser")")).diags, "KOMPOU1807"));
    CHECK(linuxCheck(linuxDefinition(kLinuxNames, "", R"(, "scope": "perUserOrMachine")")).ok);
}

TEST(linux_windows_only_declarations) {
    auto c = linuxCheck(linuxDefinition(kLinuxNames, R"(, "condition": "VersionNT",
        "registry": [{ "key": "Software\\Unit", "name": "x", "value": "1" }],
        "shortcuts": [{ "directory": "ProgramMenuFolder", "name": "Unit", "target": "[#Bin]" }],
        "duplicateFiles": [{ "file": "Bin", "name": "copy.txt" }])", "",
                                        R"(, "launchConditions": [{ "condition": "VersionNT >= 603", "message": "Windows 8.1" }])"));
    CHECK(!c.ok);
    size_t windowsOnly = 0;
    for (auto& i : c.diags.items) windowsOnly += i.code == "KOMPOU1805";
    CHECK_EQ(windowsOnly, size_t(4));  // condition, registry, shortcuts, launchConditions
    CHECK(hasCode(c.diags, "KOMPOU1806"));
    // A feature that is not installed by default is in the package, with a warning.
    auto optional = linuxCheck(replaceAll(linuxDefinition(), R"("title": "Main")", R"("title": "Main", "level": 3)"));
    CHECK(optional.ok && hasCode(optional.diags, "KOMPOU1813"));
}

#if KOMPOU_LINUX_TARGETS
namespace fs = std::filesystem;

// Writing .deb files. What dpkg makes of them: tests/linux/install-check.sh.

/// Like tar -t and more: "path|mode|type|size|link|data" per entry, GNU long names put together.
std::vector<std::string> readTar(const std::string& tar) {
    std::vector<std::string> out;
    std::string longPath, longLink;
    for (size_t at = 0; at + 512 <= tar.size() && tar[at];) {
        auto text = [&](size_t offset, size_t size) { return std::string(tar.substr(at + offset, size).c_str()); };
        unsigned sum = 0;
        for (size_t i = 0; i < 512; ++i) sum += i >= 148 && i < 156 ? ' ' : uint8_t(tar[at + i]);
        CHECK_EQ(std::stoul(text(148, 8), nullptr, 8), (unsigned long)(sum));
        const size_t size = std::stoul(text(124, 12), nullptr, 8);
        const std::string data = tar.substr(at + 512, size);
        const char type = tar[at + 156];
        if (type == 'L') longPath = data.c_str();
        else if (type == 'K') longLink = data.c_str();
        else {
            out.push_back((longPath.empty() ? text(0, 100) : longPath) + "|" + text(100, 8) + "|" + type + "|" + std::to_string(size) + "|" +
                          (longLink.empty() ? text(157, 100) : longLink) + "|" + data);
            longPath.clear(), longLink.clear();
        }
        at += 512 + (size + 511) / 512 * 512;
    }
    return out;
}

TEST(linux_tar) {
    std::string tar;
    linuxpkg::TarWriter w([&](const char* p, size_t n) { tar.append(p, n); }, 1700000000);
    const std::string exact(100, 'x'), longer = "./" + std::string(120, 'y');
    w.directory("./opt/", 0755);
    w.file("./a", 0644, "hello");
    w.file(exact, 0755, std::string(512, 'z'));
    w.link(longer, "/" + longer);
    w.finish();
    CHECK_EQ(tar.size() % 512, size_t(0));
    auto entries = readTar(tar);
    CHECK_EQ(entries.size(), size_t(4));
    CHECK_EQ(entries[0], std::string("./opt/|0000755|5|0||"));
    CHECK_EQ(entries[1], std::string("./a|0000644|0|5||hello"));
    CHECK_EQ(entries[2], exact + "|0000755|0|512||" + std::string(512, 'z'));
    CHECK_EQ(entries[3], longer + "|0000777|2|0|/" + longer + "|");
}

/// A 64-bit or 32-bit ELF file, little or big endian, that loads `needed`, with `versions` of the symbols of the first one.
std::string elfFile(uint16_t machine, const std::vector<std::string>& needed, const std::string& soname = {}, bool wide = true, bool big = false,
                    const std::vector<std::string>& versions = {}) {
    std::string out(0x400, '\0');
    auto put = [&](size_t at, uint64_t v, int size) {
        for (int i = 0; i < size; ++i) out[at + size_t(big ? size - 1 - i : i)] = char(v >> (8 * i));
    };
    const int word = wide ? 8 : 4;
    out.replace(0, 4, "\x7F" "ELF");
    out[4] = wide ? 2 : 1;
    out[5] = big ? 2 : 1;
    put(18, machine, 2);
    put(wide ? 32 : 28, 0x40, word);
    put(wide ? 54 : 42, wide ? 56 : 32, 2);
    put(wide ? 56 : 44, 2, 2);
    auto segment = [&](size_t at, uint32_t type, uint64_t offset, uint64_t address, uint64_t size) {
        put(at, type, 4);
        put(at + (wide ? 8 : 4), offset, word);
        put(at + (wide ? 16 : 8), address, word);
        put(at + (wide ? 32 : 16), size, word);
    };
    segment(0x40, 1, 0x100, 0x10100, 0x300);
    segment(0x40 + (wide ? 56 : 32), 2, 0x100, 0x10100, 0x100);
    size_t at = 0x100, text = 0x201;
    auto entry = [&](uint64_t tag, uint64_t value) {
        put(at, tag, word);
        put(at + size_t(word), value, word);
        at += size_t(2 * word);
    };
    auto string = [&](const std::string& s) {
        out.replace(text, s.size(), s);
        text += s.size() + 1;
        return text - s.size() - 1 - 0x200;
    };
    for (auto& n : needed) entry(1, string(n));
    if (!soname.empty()) entry(14, string(soname));
    if (!versions.empty()) {
        // One library with a list of versions, after the strings.
        entry(0x6FFFFFFE, 0x10340);
        entry(0x6FFFFFFF, 1);
        put(0x342, versions.size(), 2);
        put(0x344, 1, 4);  // the first string
        put(0x348, 16, 4);
        for (size_t i = 0; i < versions.size(); ++i) {
            put(0x350 + 16 * i + 8, string(versions[i]), 4);
            put(0x350 + 16 * i + 12, i + 1 < versions.size() ? 16 : 0, 4);
        }
    }
    entry(5, 0x10200);
    return out;
}

TEST(linux_elf) {
    auto read = [](const std::string& bytes) {
        std::istringstream in(bytes);
        return linuxpkg::readElf(in);
    };
    for (bool wide : {true, false})
        for (bool big : {true, false}) {
            auto elf = read(elfFile(linuxpkg::kElfArm64, {"libc.so.6", "libm.so.6"}, "libunit.so.1", wide, big, {"GLIBC_2.17", "GLIBC_2.34"}));
            CHECK(elf.has_value());
            CHECK_EQ(elf->machine, linuxpkg::kElfArm64);
            CHECK_EQ(elf->soname, std::string("libunit.so.1"));
            CHECK_EQ(join(elf->needed, " "), std::string("libc.so.6 libm.so.6"));
            CHECK_EQ(elf->wide, wide);
            CHECK_EQ(elf->versions.size(), size_t(2));
            CHECK_EQ(elf->versions[1].first + " " + elf->versions[1].second, std::string("libc.so.6 GLIBC_2.34"));
        }
    CHECK(!read("#!/bin/sh\n").has_value());
    CHECK(!read("").has_value());
    // Damaged files: cut anywhere, or with offsets that lead nowhere.
    const auto whole = elfFile(linuxpkg::kElfX64, {"libc.so.6"}, "", true, false, {"GLIBC_2.17", "GLIBC_2.34"});
    for (size_t n = 0; n < whole.size(); n += 7) read(whole.substr(0, n));
    for (size_t at = 16; at < 0x380; ++at) {
        auto bad = whole;
        bad[at] = '\xFF';
        read(bad);
    }
}

struct LinuxLowered : LinuxChecked {
    linuxpkg::Product product;
    const linuxpkg::Item* item(const std::string& path) const {
        for (auto& i : product.items)
            if (i.path == path) return &i;
        return nullptr;
    }
};

/// The definition with the files of `files` (name -> content) in /opt/unit-app.
LinuxLowered linuxLower(const std::string& folder, const std::map<std::string, std::string>& files, const std::string& linux = kLinuxNames,
                        const std::string& product = {}, const std::string& target = "LinuxOptFolder", const std::string& format = "deb") {
    const auto dir = scratch("linux-" + folder).u8string();
    std::string list;
    for (auto& [name, content] : files) {
        std::ofstream(fs::u8path(dir) / fs::u8path(name), std::ios::binary) << content;
        list += (list.empty() ? "\"" : ", \"") + name + "\"";
    }
    auto json = replaceAll(linuxDefinition(linux, "", product), R"("file": "hello.txt")", "\"files\": [" + list + "]");
    if (target != "LinuxOptFolder") json = replaceAll(json, R"("directory": "APP")", "\"directory\": \"" + target + "\"");
    LinuxLowered l;
    if (!ir::packageFromJson(json, dir, l.pkg, l.diags)) return l;
    l.ok = linuxpkg::check(l.pkg, format, l.layout, l.diags);
    if (l.ok) l.product = linuxpkg::lower(l.pkg, l.layout, format, l.diags);
    return l;
}

TEST(linux_lower) {
    const std::string names = kLinuxNames;
    auto l = linuxLower("files", {{"run", "#!/bin/sh\n"}, {"empty", ""}, {"a.txt", "text"}, {"app.conf", "x"}},
                        names + R"(, "links": { "/usr/bin/run": "/opt/unit-app/run" }, "configFiles": ["/opt/unit-app/app.conf"])");
    CHECK(l.ok && l.diags.items.empty());
    CHECK_EQ(l.item("/opt/unit-app/run")->mode, 0755u);
    CHECK_EQ(l.item("/opt/unit-app/a.txt")->mode, 0644u);
    CHECK_EQ(l.item("/opt/unit-app/empty")->mode, 0644u);
    CHECK(l.item("/opt/unit-app/app.conf")->config && !l.item("/opt/unit-app/a.txt")->config);
    CHECK(l.item("/opt")->directory && l.item("/usr/bin")->directory);
    CHECK_EQ(l.item("/usr/bin/run")->link, std::string("/opt/unit-app/run"));
    CHECK_EQ(l.product.items.front().path, std::string("/opt"));
    // Files below /etc are configuration files.
    CHECK(linuxLower("etc", {{"a.conf", "x"}}, kLinuxNames, "", "LinuxEtcFolder").item("/etc/a.conf")->config);
    // Links to something that is not in the package, to themselves, and over a file.
    for (auto to : {"/opt/unit-app/gone", "/opt/unit-app/A.txt", "/usr/bin/run"})
        CHECK(hasCode(linuxLower("link", {{"a.txt", "x"}}, names + R"(, "links": { "/usr/bin/run": ")" + to + "\" }").diags, "KOMPOU1810"));
    CHECK(hasCode(linuxLower("over", {{"a.txt", "x"}}, names + R"(, "links": { "/opt/unit-app/a.txt": "/opt/unit-app" })").diags, "KOMPOU4202"));
    CHECK(hasCode(linuxLower("conf", {{"a.txt", "x"}}, names + R"(, "configFiles": ["/opt/unit-app"])").diags, "KOMPOU1811"));
}

TEST(linux_source_links) {
    const auto dir = scratch("linux-links").u8string();
    std::error_code ec;
    std::ofstream(fs::u8path(dir) / "libx.so.1.2") << "x";
    fs::create_symlink("libx.so.1.2", fs::u8path(dir) / "libx.so.1", ec);
    if (ec) return;  // Windows without the developer mode
    fs::create_symlink("../gone", fs::u8path(dir) / "gone", ec);
    auto lower = [&](const std::string& files) {
        LinuxLowered l;
        ir::packageFromJson(replaceAll(linuxDefinition(), R"("file": "hello.txt")", "\"files\": [" + files + "]"), dir, l.pkg, l.diags);
        l.ok = linuxpkg::check(l.pkg, "deb", l.layout, l.diags);
        l.product = linuxpkg::lower(l.pkg, l.layout, "deb", l.diags);
        return l;
    };
    auto good = lower(R"("libx.so.1.2", "libx.so.1")");
    CHECK(good.ok && good.diags.items.empty());
    CHECK_EQ(good.item("/opt/unit-app/libx.so.1")->link, std::string("libx.so.1.2"));
    CHECK(hasCode(lower(R"("libx.so.1")").diags, "KOMPOU1810"));
    CHECK(hasCode(lower(R"("gone")").diags, "KOMPOU1810"));
}

TEST(linux_programs) {
    const std::string names = kLinuxNames, app = elfFile(linuxpkg::kElfX64, {"libc.so.6", "libown.so.1", "libbeside.so"});
    const std::map<std::string, std::string> files = {
        {"app", app}, {"libown.so.1.2", elfFile(linuxpkg::kElfX64, {}, "libown.so.1")}, {"libbeside.so", elfFile(linuxpkg::kElfX64, {})}};
    auto l = linuxLower("elf", files);
    CHECK_EQ(l.item("/opt/unit-app/app")->mode, 0755u);
    CHECK_EQ(l.diags.items.size(), size_t(1));  // the libraries of its own are not missing
    CHECK(hasCode(l.diags, "KOMPOU1815"));
    CHECK(l.diags.items[0].message.find("load libc.so.6, and") != std::string::npos);
    CHECK(linuxLower("elf-depends", files, names + R"(, "deb": { "depends": ["libc6"] })").diags.items.empty());
    CHECK(hasCode(linuxLower("elf-arm64", files, names, R"(, "platform": "arm64")").diags, "KOMPOU1814"));
}

TEST(linux_control) {
    const std::string names = kLinuxNames;
    auto l = linuxLower("control", {{"a.txt", std::string(1025, 'x')}},
                        names + R"json(, "version": "2.0~rc1", "description": "One.\n\nTwo.\r\n  code", "homepage": "https://example.com",
                           "deb": { "depends": ["libc6 (>= 2.35)", "a1 | b1"], "recommends": ["r1"], "conflicts": ["c1"], "replaces": ["c1"], "section": "sound" })json",
                        R"(, "platform": "arm64", "description": "A unit test\nmore")");
    CHECK_EQ(linuxpkg::debControl(l.product), std::string("Package: unit-app\nVersion: 2.0~rc1\nArchitecture: arm64\nMaintainer: Unit <unit@example.com>\n"
        "Installed-Size: 4\nDepends: libc6 (>= 2.35), a1 | b1\nRecommends: r1\nConflicts: c1\nReplaces: c1\nSection: sound\nPriority: optional\n"
        "Homepage: https://example.com\nDescription: A unit test\n One.\n .\n Two.\n   code\n"));
    CHECK(linuxpkg::debControl(linuxLower("control-revision", {{"a.txt", ""}}, kLinuxNames + std::string(R"(, "epoch": 2, "revision": "1")")).product).find("\nVersion: 2:1.0.0-1\n") != std::string::npos);
    CHECK_EQ(linuxpkg::debControl(linuxLower("control-min", {{"a.txt", ""}}).product),
             std::string("Package: unit-app\nVersion: 1.0.0\nArchitecture: amd64\nMaintainer: Unit <unit@example.com>\nInstalled-Size: 2\nPriority: optional\n"
                         "Description: Unit\n"));
}

TEST(linux_scripts) {
    CHECK(linuxpkg::debScripts(linuxLower("no-scripts", {{"a.txt", ""}}).product).empty());
    CHECK(linuxpkg::isManagedUnit("a.service", "[Unit]\n[Install]\r\nWantedBy=x\n"));
    CHECK(linuxpkg::isManagedUnit("a.timer", "[Install]\n"));
    CHECK(!linuxpkg::isManagedUnit("a.service", "[Unit]\n# [Install]\n"));
    CHECK(!linuxpkg::isManagedUnit("a@.service", "[Install]\n"));
    CHECK(!linuxpkg::isManagedUnit("a.target", "[Install]\n"));
    CHECK(!linuxpkg::isManagedUnit("a;reboot.service", "[Install]\n"));
    auto l = linuxLower("units", {{"b.service", "[Install]\n"}, {"a.socket", "[Install]\n"}, {"c.service", "[Service]\n"}}, kLinuxNames, "", "LinuxSystemdSystemFolder");
    CHECK_EQ(join(l.product.units, " "), std::string("a.socket b.service"));
    auto scripts = linuxpkg::debScripts(l.product);
    CHECK_EQ(scripts.size(), size_t(3));  // no preinst
    CHECK_EQ(scripts[0].first + scripts[1].first + scripts[2].first, std::string("postinstpostrmprerm"));
    // A script of the definition keeps its own options and ends in a subshell.
    linuxpkg::Product p;
    p.preinstall = "#!/bin/sh -eu\nexit 0";
    scripts = linuxpkg::debScripts(p);
    CHECK_EQ(scripts.size(), size_t(1));
    CHECK_EQ(scripts[0].second, std::string("#!/bin/sh\n# Written by Kompou.\nset -e\npreinstall() (\nset +e\nset -eu\nexit 0\n)\ncase \"$1\" in\n"
                                            "install)\n    preinstall install\n    ;;\nupgrade)\n    preinstall upgrade\n    ;;\nesac\nexit 0\n"));
    p.preinstall = "#!/bin/sh";  // a first line alone
    CHECK(linuxpkg::debScripts(p)[0].second.find("preinstall() (\nset +e\n)\n") != std::string::npos);
}

TEST(linux_build_deb) {
    const std::string names = kLinuxNames;
    auto l = linuxLower("deb", {{"run", "#!/bin/sh\n"}, {"app.conf", "x"}}, names + R"(, "configFiles": ["/opt/unit-app/app.conf"])");
    const auto out = scratch("linux-deb-out");
    std::vector<std::string> built;
    for (auto name : {"1.deb", "2.deb"}) {
        const auto path = (out / name).u8string();
        CHECK(linuxpkg::buildDeb(l.product, path, 1700000000, l.diags));
        std::ifstream in(fs::u8path(path), std::ios::binary);
        built.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(built[0] == built[1]);
    // The members of the ar archive, in the order that dpkg needs.
    std::map<std::string, std::string> members;
    std::string order;
    CHECK_EQ(built[0].substr(0, 8), std::string("!<arch>\n"));
    for (size_t at = 8; at + 60 <= built[0].size();) {
        auto name = built[0].substr(at, built[0].find(' ', at) - at);
        size_t size = std::stoul(built[0].substr(at + 48, 10));
        CHECK_EQ(built[0].substr(at + 58, 2), std::string("`\n"));
        members[name] = built[0].substr(at + 60, size);
        order += name + " ";
        at += 60 + size + size % 2;
    }
    CHECK_EQ(order, std::string("debian-binary control.tar.gz data.tar.gz "));
    CHECK_EQ(members["debian-binary"], std::string("2.0\n"));
    auto control = readTar(gzipDecompress(members["control.tar.gz"]).value_or(""));
    CHECK_EQ(control.size(), size_t(3));
    CHECK_EQ(control[1], std::string("./conffiles|0000644|0|23||/opt/unit-app/app.conf\n"));
    auto data = readTar(gzipDecompress(members["data.tar.gz"]).value_or(""));
    CHECK_EQ(data.size(), size_t(5));
    CHECK_EQ(data[0], std::string("./|0000755|5|0||"));
    CHECK_EQ(data[4], std::string("./opt/unit-app/run|0000755|0|10||#!/bin/sh\n"));
    // A file that is gone, and one that grew shorter: an error, and nothing is left behind.
    for (auto& item : l.product.items)
        if (item.path == "/opt/unit-app/run") item.size = 11;
    const auto broken = (out / "broken.deb").u8string();
    CHECK(!linuxpkg::buildDeb(l.product, broken, 1700000000, l.diags));
    CHECK(hasCode(l.diags, "KOMPOU4203"));
    CHECK(!fs::exists(fs::u8path(broken)) && !fs::exists(fs::u8path(broken + ".partial")));
}

// Writing .rpm files. What rpm makes of them: tests/linux/install-check-rpm.sh.

const char* const kRpmNames = R"("packageName": "unit-app", "maintainer": "Unit <unit@example.com>", "rpm": { "license": "MIT" })";

/// The entries of a header structure at `at`, which is moved behind it: tag -> values, separated by "|".
std::map<uint32_t, std::string> readRpmHeader(const std::string& rpm, size_t& at) {
    auto number = [&](size_t p, size_t size) {
        uint64_t v = 0;
        for (size_t i = 0; i < size; ++i) v = v << 8 | uint8_t(rpm.at(p + i));
        return v;
    };
    CHECK_EQ(rpm.substr(at, 8), std::string("\x8E\xAD\xE8\x01\0\0\0\0", 8));
    const size_t entries = number(at + 8, 4), size = number(at + 12, 4), index = at + 16, data = index + 16 * entries;
    std::map<uint32_t, std::string> out;
    uint32_t last = 0;
    for (size_t e = index; e < data; e += 16) {
        const auto tag = uint32_t(number(e, 4)), type = uint32_t(number(e + 4, 4));
        const size_t count = number(e + 12, 4), width = type == 3 ? 2 : type == 4 ? 4 : 8;
        size_t p = data + number(e + 8, 4);
        CHECK(tag > last);
        last = tag;
        std::string text;
        if (type == 7) {  // the region: its trailer leads back to the start of the index
            CHECK_EQ(number(p, 4), uint64_t(tag));
            CHECK_EQ(uint32_t(0 - number(p + 8, 4)), uint32_t(16 * entries));
            CHECK_EQ(p + 16, data + size);
        } else if (type == 6 || type == 8 || type == 9) {
            for (size_t i = 0; i < count; ++i) {
                text += (i ? "|" : "") + std::string(rpm.c_str() + p);
                p = rpm.find('\0', p) + 1;
            }
        } else {
            CHECK_EQ((p - data) % width, size_t(0));
            for (size_t i = 0; i < count; ++i) text += (i ? "|" : "") + std::to_string(number(p + i * width, width));
        }
        out[tag] = text;
    }
    at = data + size;
    return out;
}

TEST(linux_build_rpm) {
    const std::string names = kLinuxNames;
    auto l = linuxLower("rpm", {{"run", "#!/bin/sh\n"}, {"app.conf", "x"}, {"app", elfFile(linuxpkg::kElfX64, {"libc.so.6", "plugin.so"}, "", true, false, {"GLIBC_2.34"})}},
                        names + R"json(, "version": "2.0~rc1", "configFiles": ["/opt/unit-app/app.conf"], "links": { "/usr/bin/run": "/opt/unit-app/run" },
                           "postinstall": "run", "rpm": { "license": "MIT", "requires": ["gtk3 >= 3.24"], "obsoletes": ["old-app < 2"] })json", "", "LinuxOptFolder", "rpm");
    CHECK(l.ok && l.diags.items.empty());  // no KOMPOU1815: the libraries are in the package
    CHECK_EQ(join(l.product.libraries, " "), std::string("libc.so.6()(64bit) libc.so.6(GLIBC_2.34)(64bit)"));
    const auto out = scratch("linux-rpm-out");
    std::vector<std::string> built;
    for (auto name : {"1.rpm", "2.rpm"}) {
        const auto path = (out / name).u8string();
        CHECK(linuxpkg::buildRpm(l.product, path, 1700000000, l.diags));
        std::ifstream in(fs::u8path(path), std::ios::binary);
        built.emplace_back(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
    }
    CHECK(built[0] == built[1]);
    const auto& rpm = built[0];
    CHECK_EQ(rpm.substr(0, 4), std::string("\xED\xAB\xEE\xDB"));
    CHECK_EQ(rpm.substr(10, 17), std::string("unit-app-2.0~rc1-1").substr(0, 17));
    size_t at = 96;
    auto signature = readRpmHeader(rpm, at);
    at = (at + 7) / 8 * 8;
    const size_t start = at;
    auto h = readRpmHeader(rpm, at);
    CHECK_EQ(signature[1000], std::to_string(rpm.size() - start));
    CHECK_EQ(signature[269], sha1Hex(rpm.substr(start, at - start)));
    CHECK_EQ(signature[273], sign::sha256Hex(rpm.substr(start, at - start)));
    CHECK_EQ(h[5092], sign::sha256Hex(rpm.substr(at)));
    const auto payload = gzipDecompress(rpm.substr(at)).value_or("");
    CHECK_EQ(h[5097], sign::sha256Hex(payload));
    CHECK_EQ(signature[1007], std::to_string(payload.size()));
    CHECK_EQ(h[1000] + " " + h[1001] + " " + h[1002] + " " + h[1022] + " " + h[1011], std::string("unit-app 2.0~rc1 1 x86_64 Kompou tests"));
    CHECK_EQ(h[1044], std::string("unit-app-2.0~rc1-1.src.rpm"));
    // The folders of the system are not in it, those of the product are.
    CHECK_EQ(h[1118], std::string("/opt/|/opt/unit-app/|/usr/bin/"));
    CHECK_EQ(h[1117], std::string("unit-app|app|app.conf|run|run"));
    CHECK_EQ(h[1116], std::string("0|1|1|1|2"));
    CHECK_EQ(h[1030], std::string("16877|33261|33188|33261|41471"));  // 040755, 0100755, 0100644, 0100755, 0120777
    CHECK_EQ(h[1037], std::string("0|0|17|0|0"));
    CHECK_EQ(h[1036], std::string("||||/opt/unit-app/run"));
    CHECK_EQ(h[1035].substr(0, 1) + h[1035].substr(h[1035].size() - 1), std::string("||"));  // none for the folder and the link
    CHECK(h[1035].find(sign::sha256Hex("#!/bin/sh\n")) != std::string::npos);
    CHECK_EQ(h[1049], std::string("/bin/sh|gtk3|libc.so.6()(64bit)|libc.so.6(GLIBC_2.34)(64bit)|rpmlib(CompressedFileNames)|rpmlib(FileDigests)|"
                                  "rpmlib(PayloadFilesHavePrefix)|rpmlib(TildeInVersions)"));
    CHECK_EQ(h[1048], std::string("1280|12|16384|16384|16777226|16777226|16777226|16777226"));
    CHECK_EQ(h[1090] + h[1115] + h[1114], std::string("old-app22"));
    CHECK(h.count(1024) && !h.count(1023) && !h.count(1025) && !h.count(1026));
    // The archive: each entry starts at a multiple of four.
    std::string entries;
    for (size_t p = 0; p + 110 <= payload.size();) {
        CHECK_EQ(payload.substr(p, 6), std::string("070701"));
        const size_t size = std::stoul(payload.substr(p + 54, 8), nullptr, 16), name = std::stoul(payload.substr(p + 94, 8), nullptr, 16);
        entries += std::string(payload.c_str() + p + 110) + " ";
        p = (p + 110 + name + 3) / 4 * 4;
        p = (p + size + 3) / 4 * 4;
        if (entries.find("TRAILER") != std::string::npos) CHECK_EQ(p, payload.size());
    }
    CHECK_EQ(entries, std::string("./opt/unit-app ./opt/unit-app/app ./opt/unit-app/app.conf ./opt/unit-app/run ./usr/bin/run TRAILER!!! "));
    // An epoch and a release: in the name of the source package there is no epoch.
    auto other = l.product;
    other.version = "2.0", other.epoch = 3, other.revision = "4~rc^1";
    auto text = linuxpkg::rpmHeader(other, {}, {}, 1700000000);
    size_t from = 0;
    h = readRpmHeader(text, from);
    CHECK_EQ(h[1001] + " " + h[1002] + " " + h[1003] + " " + h[1044], std::string("2.0 4~rc^1 3 unit-app-2.0-4~rc^1.src.rpm"));
    CHECK_EQ(h[1113], std::string("3:2.0-4~rc^1|3:2.0-4~rc^1"));
    CHECK(h[1049].find("rpmlib(TildeInVersions)") != std::string::npos && h[1049].find("rpmlib(CaretInVersions)") != std::string::npos);
    // A file that grew shorter: an error, and nothing is left behind.
    for (auto& item : l.product.items)
        if (item.path == "/opt/unit-app/run") item.size = 11;
    const auto broken = (out / "broken.rpm").u8string();
    CHECK(!linuxpkg::buildRpm(l.product, broken, 1700000000, l.diags));
    CHECK(hasCode(l.diags, "KOMPOU4203"));
    CHECK(!fs::exists(fs::u8path(broken)) && !fs::exists(fs::u8path(broken + ".partial")));
}

TEST(linux_rpm_contents) {
    // The hosts of Fedora look for LV2 plug-ins in the folder of 64-bit libraries.
    const auto& lv2 = *linuxpkg::findLinuxFolder("LinuxLV2Folder");
    CHECK_EQ(linuxpkg::folderPath(lv2, "deb", ir::Platform::X64), std::string("/usr/lib/lv2"));
    CHECK_EQ(linuxpkg::folderPath(lv2, "rpm", ir::Platform::X86), std::string("/usr/lib/lv2"));
    CHECK_EQ(linuxpkg::folderPath(lv2, "rpm", ir::Platform::Arm64), std::string("/usr/lib64/lv2"));
    CHECK_EQ(linuxpkg::folderPath(*linuxpkg::findLinuxFolder("LinuxVST3Folder"), "rpm", ir::Platform::X64), std::string("/usr/lib/vst3"));
    // Shared libraries: a folder for the processor in a .deb.
    std::string folders;
    for (auto* target : {"deb", "rpm"})
        for (auto platform : {ir::Platform::X64, ir::Platform::X86, ir::Platform::Arm64}) folders += linuxpkg::folderPath(*linuxpkg::findLinuxFolder("LinuxLibraryFolder"), target, platform) + " ";
    CHECK_EQ(folders, std::string("/usr/lib/x86_64-linux-gnu /usr/lib/i386-linux-gnu /usr/lib/aarch64-linux-gnu /usr/lib64 /usr/lib /usr/lib64 "));
    // Programs for another processor, and 32-bit ones.
    auto libraries = [](uint16_t machine, bool wide, const char* platform) {
        return join(linuxLower("rpm-elf", {{"app", elfFile(machine, {"libc.so.6"}, "", wide, false, {"GLIBC_2.1"})}}, kRpmNames,
                               ", \"platform\": \"" + std::string(platform) + "\"", "LinuxOptFolder", "rpm").product.libraries, " ");
    };
    CHECK_EQ(libraries(linuxpkg::kElf386, false, "x86"), std::string("libc.so.6 libc.so.6(GLIBC_2.1)"));
    CHECK_EQ(libraries(linuxpkg::kElfArm64, true, "x64"), std::string());
    // Folders that other packages have too are left to them.
    linuxpkg::Product p;
    for (auto path : {"/etc", "/etc/unit", "/opt", "/opt/unit", "/usr", "/usr/lib", "/usr/lib/unit", "/usr/lib/vst3", "/usr/lib/vst3/Unit.vst3", "/usr/lib64/lv2", "/usr/lib64/lv2/unit.lv2", "/usr/lib64/unit", "/usr/libexec", "/usr/libexec/unit", "/usr/local", "/usr/local/bin", "/usr/local/share/man/man1", "/usr/local/unit", "/usr/sbin",
                      "/usr/share", "/usr/share/icons", "/usr/share/icons/hicolor", "/usr/share/icons/hicolor/48x48", "/usr/share/icons/hicolor/48x48/apps",
                      "/usr/share/icons/hicolor/48x48/apps/unit", "/usr/share/man", "/usr/share/man/man1", "/var", "/var/lib", "/var/lib/unit", "/var/log", "/var/log/unit"}) {
        linuxpkg::Item item;
        item.path = path;
        item.directory = true;
        p.items.push_back(item);
    }
    std::string own;
    for (auto& item : linuxpkg::rpmItems(p)) own += item.path + " ";
    CHECK_EQ(own, std::string("/etc/unit /opt/unit /usr/lib/unit /usr/lib/vst3/Unit.vst3 /usr/lib64/lv2/unit.lv2 /usr/lib64/unit /usr/libexec/unit /usr/local/unit /usr/share/icons/hicolor/48x48/apps/unit /var/lib/unit /var/log/unit "));
}

TEST(linux_rpm_scripts) {
    auto none = linuxpkg::rpmScripts(linuxLower("rpm-no-scripts", {{"a.txt", ""}}).product);
    CHECK((none.pre + none.post + none.preun + none.postun + none.posttrans).empty());
    linuxpkg::Product p;
    p.name = "unit-app";
    p.preremove = "#!/bin/sh -e\necho";
    auto scripts = linuxpkg::rpmScripts(p);
    CHECK((scripts.pre + scripts.post + scripts.postun + scripts.posttrans).empty());
    CHECK_EQ(scripts.preun, std::string("#!/bin/sh\n# Written by Kompou.\nset -e\npreremove() (\nset +e\nset -e\necho\n)\n"
                                        "if [ \"$1\" -eq 0 ]; then\npreremove remove\nfi\nexit 0\n"));
    p.units = {"a.service", "b.timer"};
    scripts = linuxpkg::rpmScripts(p);
    CHECK(!scripts.pre.empty() && !scripts.post.empty() && !scripts.postun.empty() && scripts.posttrans.empty());
    CHECK(scripts.pre.find("> /run/unit-app.units") != std::string::npos);
    CHECK(scripts.post.find("rm -f /run/unit-app.units") != std::string::npos);
    CHECK(scripts.preun.find("stop a.service b.timer") < scripts.preun.find("preremove remove"));
    // The package with the earlier name is removed after %post: the list is kept for %posttrans.
    p.rpm.obsoletes = {"old-app"};
    scripts = linuxpkg::rpmScripts(p);
    CHECK(scripts.post.find("rm -f") == std::string::npos);
    CHECK(scripts.posttrans.find("rm -f /run/unit-app.units") != std::string::npos && scripts.posttrans.find("systemctl start $units") != std::string::npos);
}

TEST(linux_modes) {
    auto with = [](const std::string& modes, const char* format = "deb") {
        return linuxLower("modes", {{"run", "#!/bin/sh\n"}, {"a.txt", "x"}}, kRpmNames + std::string(R"(, "links": { "/usr/bin/run": "/opt/unit-app/run" }, "modes": { )") + modes + " }", {}, "LinuxOptFolder", format);
    };
    for (auto* format : {"deb", "rpm"}) {
        const auto l = with(R"("/opt/unit-app/run": "4750", "/opt/unit-app/a.txt": "600", "/opt/unit-app": "0000")", format);
        CHECK(l.ok && l.diags.items.empty());
        CHECK_EQ(l.item("/opt/unit-app/run")->mode, 04750u);
        CHECK_EQ(l.item("/opt/unit-app/a.txt")->mode, 0600u);
        CHECK_EQ(l.item("/opt/unit-app")->mode, 0u);
        for (auto path : {"/usr/bin/run", "/opt", "/usr/bin", "/opt/unit-app/gone", "opt/unit-app/run", "/opt/unit-app/"})
            CHECK(hasCode(with("\"" + std::string(path) + "\": \"0755\"", format).diags, "KOMPOU1820"));
    }
}

// Fedora 42 made /usr/sbin a link to bin: rpm does not install a package there that has one name in both.
TEST(linux_rpm_sbin) {
    auto warns = [](const std::string& links, const char* format, const std::map<std::string, std::string>& files = {{"run", "#!/bin/sh\n"}}) {
        const auto l = linuxLower("rpm-sbin", files, kRpmNames + std::string(", \"links\": { ") + links + " }", {}, "LinuxUsrBinFolder", format);
        CHECK(l.ok && l.diags.count(Severity::Error) == 0);
        return hasCode(l.diags, "KOMPOU1818");
    };
    CHECK(warns(R"("/usr/sbin/run": "/usr/bin/run")", "rpm"));
    CHECK(!warns(R"("/usr/sbin/run": "/usr/bin/run")", "deb"));
    CHECK(!warns(R"("/usr/sbin/run-too": "/usr/bin/run")", "rpm"));
    CHECK(warns(R"("/usr/local/bin/x": "/usr/bin/run", "/usr/local/sbin/x": "/usr/bin/run")", "rpm"));
    CHECK(!warns(R"("/usr/local/bin/x": "/usr/bin/run", "/usr/sbin/x": "/usr/bin/run")", "rpm"));
}

// What an installed product is known by, which a release cannot change any more.
TEST(linux_package_names_are_frozen) {
    auto l = linuxLower("frozen", {{"a.txt", ""}});
    CHECK(linuxpkg::debControl(l.product).rfind("Package: unit-app\nVersion: 1.0.0\nArchitecture: amd64\n", 0) == 0);
    std::string folders;
    for (auto& f : linuxpkg::linuxFolders()) folders += std::string(f.id) + "=" + f.path + "\n";
    CHECK_EQ(folders, std::string("LinuxOptFolder=/opt\nLinuxUsrBinFolder=/usr/bin\nLinuxUsrSbinFolder=/usr/sbin\nLinuxUsrLibFolder=/usr/lib\nLinuxLibraryFolder=/usr/lib64\n"
        "LinuxUsrLibexecFolder=/usr/libexec\nLinuxUsrShareFolder=/usr/share\nLinuxUsrLocalFolder=/usr/local\n"
        "LinuxEtcFolder=/etc\nLinuxVarLibFolder=/var/lib\nLinuxVarLogFolder=/var/log\nLinuxVarCacheFolder=/var/cache\nLinuxApplicationsFolder=/usr/share/applications\nLinuxIconsFolder=/usr/share/icons/hicolor\n"
        "LinuxMimePackagesFolder=/usr/share/mime/packages\nLinuxFontsFolder=/usr/share/fonts\nLinuxSystemdSystemFolder=/usr/lib/systemd/system\n"
        "LinuxVST3Folder=/usr/lib/vst3\nLinuxCLAPFolder=/usr/lib/clap\nLinuxLV2Folder=/usr/lib/lv2\n"));
}
#endif

#if KOMPOU_MACOS_TARGETS
// ---------------------------------------------------------------------------
// Writing .pkg files (src/pkg): the formats, then the whole product archive. Down to the end of the file, the
// writers of the macOS targets (KOMPOU_MACOS_TARGETS).

TEST(pkg_gzip_writer_and_cksum) {
    std::string text;
    for (int i = 0; i < 40000; ++i) text += "payload " + std::to_string(i * 7919 % 1000) + "\n";
    std::string streamed;
    {
        GzipWriter gz([&](const char* p, size_t n) { streamed.append(p, n); });
        for (size_t at = 0; at < text.size(); at += 777) gz.write(text.substr(at, 777));
        gz.finish();
        CHECK_EQ(gz.size(), uint64_t(text.size()));
    }
    // The same bytes as at once, however the data is split.
    CHECK(streamed == gzipCompress(text));
    CHECK(gzipDecompress(streamed) == std::optional<std::string>(text));
    // POSIX cksum: `printf 123456789 | cksum` and an empty file.
    pkg::PosixCksum c;
    c.update("1234");
    c.update("56789");
    CHECK_EQ(c.value(), 930766865u);
    CHECK_EQ(pkg::PosixCksum().value(), 0xFFFFFFFFu);
}

TEST(pkg_cpio_odc) {
    std::string out;
    pkg::CpioWriter cpio([&](const char* p, size_t n) { out.append(p, n); });
    cpio.directory(".", 040755, 0, 0, 1700000000);
    cpio.file("./a.txt", 0100644, 0, 80, 1700000000, "hello");
    cpio.link("./l", 0120755, 0, 0, 1700000000, "a.txt");
    cpio.finish();
    // magic dev ino mode uid gid nlink rdev mtime namesize filesize name
    std::string dir = "070707" "000000" "000001" "040755" "000000" "000000" "000002" "000000" "14524770400" "000002" "00000000000" + std::string(".\0", 2);
    std::string file = "070707" "000000" "000002" "100644" "000000" "000120" "000001" "000000" "14524770400" "000010" "00000000005" +
                       std::string("./a.txt\0", 8) + "hello";
    std::string link = "070707" "000000" "000003" "120755" "000000" "000000" "000001" "000000" "14524770400" "000004" "00000000005" +
                       std::string("./l\0", 4) + "a.txt";
    std::string trailer = "070707" "000000" "000000" "000000" "000000" "000000" "000001" "000000" "00000000000" "000013" "00000000000" +
                          std::string("TRAILER!!!\0", 11);
    CHECK(out == dir + file + link + trailer);
    CHECK_EQ(cpio.size(), uint64_t(out.size()));
    // More entries than an inode number has 16 bits for: the rest is in the device number, as pkgbuild writes it.
    std::string last;
    pkg::CpioWriter numbers([&](const char* p, size_t n) { last.assign(p, n); });
    for (int i = 1; i < 0x50001; ++i) numbers.directory("d", 040755, 0, 0, 0);
    CHECK_EQ(last.substr(6, 12), std::string("000005" "000000"));
    // A file of 8 GiB - 1 has a header, a larger one not.
    numbers.fileHeader("f", 0100644, 0, 0, 0, pkg::CpioWriter::kMaxFileSize);
    CHECK_EQ(last.substr(65, 11), std::string("77777777777"));
    bool tooLarge = false;
    try {
        pkg::CpioWriter([](const char*, size_t) {}).fileHeader("f", 0100644, 0, 0, 0, pkg::CpioWriter::kMaxFileSize + 1);
    } catch (const std::length_error&) {
        tooLarge = true;
    }
    CHECK(tooLarge);
}

uint32_t be32At(const std::string& s, size_t at) {
    return uint32_t(uint8_t(s[at])) << 24 | uint32_t(uint8_t(s[at + 1])) << 16 | uint32_t(uint8_t(s[at + 2])) << 8 |
           uint8_t(s[at + 3]);
}

/// The paths of a Bom as (parent id, name) in the order of its leaves, read the way lsbom reads them.
struct BomRead {
    std::vector<std::string> vars;
    std::vector<std::pair<uint32_t, std::string>> paths;
    std::vector<uint32_t> modes, sizes, cksums;
    std::map<std::string, uint64_t> sizes64;  // name -> the size in Size64
    size_t leaves = 0;
    size_t depth = 0;                         // the nodes above the leaves
    std::set<uint32_t> below;                 // the leaves that the nodes above them list
};

BomRead readBom(const std::string& b) {
    BomRead r;
    if (b.compare(0, 8, "BOMStore") != 0) return r;
    uint32_t indexOffset = be32At(b, 16), varsOffset = be32At(b, 24);
    auto block = [&](uint32_t i) {
        uint32_t at = indexOffset + 4 + 8 * i;
        return b.substr(be32At(b, at), be32At(b, at + 4));
    };
    uint32_t paths = 0, size64 = 0;
    size_t at = varsOffset + 4;
    for (uint32_t v = 0, n = be32At(b, varsOffset); v < n; ++v) {
        uint32_t index = be32At(b, at);
        size_t len = uint8_t(b[at + 4]);
        r.vars.push_back(b.substr(at + 5, len));
        if (r.vars.back() == "Paths") paths = index;
        if (r.vars.back() == "Size64") size64 = index;
        at += 5 + len;
    }
    std::string tree = block(paths);
    std::string node = block(be32At(tree, 8));
    // The nodes above the leaves: the node and the last key below it, and at the end a node alone.
    std::function<void(uint32_t)> walk = [&](uint32_t i) {
        auto n = block(i);
        if (be32At(n, 0) >> 16) {
            r.below.insert(i);
            return;
        }
        for (uint32_t k = 0; k <= (be32At(n, 0) & 0xFFFF); ++k) walk(be32At(n, 12 + 8 * k));
    };
    walk(be32At(tree, 8));
    for (; be32At(node, 0) >> 16 == 0; ++r.depth) node = block(be32At(node, 12));
    std::map<uint32_t, uint64_t> largeRecords;
    std::string large = block(be32At(block(size64), 8));
    for (uint32_t k = 0; k < (be32At(large, 0) & 0xFFFF); ++k) {
        auto size = block(be32At(large, 12 + 8 * k));
        largeRecords[be32At(block(be32At(large, 16 + 8 * k)), 0)] = uint64_t(be32At(size, 0)) << 32 | be32At(size, 4);
    }
    for (;;) {
        ++r.leaves;
        uint32_t count = be32At(node, 0) & 0xFFFF;
        for (uint32_t k = 0; k < count; ++k) {
            std::string info = block(be32At(node, 12 + 8 * k));
            std::string file = block(be32At(node, 16 + 8 * k));
            std::string rec = block(be32At(info, 4));
            r.paths.emplace_back(be32At(file, 0), file.substr(4, file.size() - 5));
            r.modes.push_back(uint32_t(uint8_t(rec[4])) << 8 | uint8_t(rec[5]));
            r.sizes.push_back(be32At(rec, 18));
            r.cksums.push_back(be32At(rec, 23));
            if (auto it = largeRecords.find(be32At(info, 4)); it != largeRecords.end()) r.sizes64[r.paths.back().second] = it->second;
        }
        uint32_t forward = be32At(node, 4);
        if (!forward) break;
        node = block(forward);
    }
    return r;
}

TEST(pkg_bom) {
    // The payload order: a folder before what is inside it.
    CHECK(pkg::payloadPathLess(".", "./a"));
    CHECK(pkg::payloadPathLess("./a", "./a/b"));
    CHECK(pkg::payloadPathLess("./a/b", "./a b"));
    CHECK(!pkg::payloadPathLess("./a", "./a"));
    CHECK(!pkg::payloadPathLess("./a/b", "./a"));
    std::vector<pkg::BomEntry> entries = {
        {"./b", true, 040755}, {".", true, 040755}, {"./a", true, 040755},
        {"./b/z", false, 0100755, 0, 0, 0, 3, 7}, {"./a/y", false, 0100644, 0, 0, 0, 5, 9}};
    auto bom = pkg::writeBom(entries);
    auto r = readBom(bom);
    CHECK((r.vars == std::vector<std::string>{"BomInfo", "Paths", "HLIndex", "VIndex", "Size64"}));
    // Ids in payload order (. a a/y b b/z); the leaf sorted by parent id, then name.
    std::vector<std::pair<uint32_t, std::string>> expected = {{0, "."}, {1, "a"}, {1, "b"}, {2, "y"}, {4, "z"}};
    CHECK(r.paths == expected);
    CHECK((r.modes == std::vector<uint32_t>{040755, 040755, 040755, 0100644, 0100755}));
    CHECK_EQ(r.sizes[3], 5u);
    CHECK_EQ(r.cksums[4], 7u);
    CHECK_EQ(be32At(bom, 12), be32At(bom, be32At(bom, 16)) - 1);  // blocks, without the null block
    CHECK(bom == pkg::writeBom(entries));
    // A symbolic link, as pkgbuild of macOS 26 writes the record of "Versions/Current -> A".
    pkg::BomEntry current{"./Current", false, 0120755, 0, 0, 0x6B22F263, 1, 1751207896};
    current.link = "A";
    const char record[] = "\x03\x01\x00\x0f\xa1\xed\0\0\0\0\0\0\0\0\x6b\x22\xf2\x63\0\0\0\x01\x01\x68\x61\x4f\xd8\0\0\0\x02" "A\0\0\0\0\0\0\0\0";
    CHECK(pkg::writeBom({{".", true, 040755}, current}).find(std::string(record, sizeof record)) != std::string::npos);
    // More paths than a node holds: leaves linked forward, under a root node.
    std::vector<pkg::BomEntry> many = {{".", true, 040755}};
    for (int i = 0; i < 1200; ++i) many.push_back({"./f" + std::to_string(1000 + i), false, 0100644, 0, 0, 0, 1, 1});
    auto big = readBom(pkg::writeBom(many));
    CHECK_EQ(big.paths.size(), size_t(1201));
    CHECK_EQ(big.leaves, size_t(3));
    CHECK_EQ(big.below.size(), size_t(3));
    CHECK_EQ(big.depth, size_t(1));
    CHECK(big.paths.back().second == "f2199");
    // ... and more leaves than a node holds: two nodes under the root.
    many.resize(1);
    for (int i = 0; i < 510 * 510; ++i) many.push_back({"./f" + std::to_string(1000000 + i), false, 0100644, 0, 0, 0, 1, 1});
    big = readBom(pkg::writeBom(many));
    CHECK_EQ(big.paths.size(), size_t(510 * 510 + 1));
    CHECK_EQ(big.leaves, size_t(511));
    CHECK_EQ(big.below.size(), size_t(511));
    CHECK_EQ(big.depth, size_t(2));
    // Files of 4 GiB or more: the lower 32 bits in the record, all of it in Size64.
    auto large = readBom(pkg::writeBom({{".", true, 040755}, {"./a", false, 0100644, 0, 0, 0, 0xFFFFFFFFull, 1},
                                        {"./b", false, 0100644, 0, 0, 0, 0x140000005ull, 1}, {"./c", false, 0100644, 0, 0, 0, 0x100000000ull, 1}}));
    CHECK((large.sizes == std::vector<uint32_t>{0, 0xFFFFFFFFu, 0x40000005u, 0}));
    CHECK((large.sizes64 == std::map<std::string, uint64_t>{{"b", 0x140000005ull}, {"c", 0x100000000ull}}));
    // "." and every parent are required.
    bool threw = false;
    try {
        pkg::writeBom({{".", true, 040755}, {"./a/b", false, 0100644}});
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
}

TEST(pkg_xar) {
    auto dir = scratch("xar");
    writeBytes(dir / "payload.bin", std::string(3000, 'p'));
    std::vector<pkg::XarFile> files(2);
    files[0].path = "Distribution";
    files[0].data = "<installer-gui-script/>";
    files[1].path = "Main.pkg/PackageInfo";
    files[1].data = "<pkg-info/>";
    pkg::XarFile payload;
    payload.path = "Main.pkg/Payload";
    payload.source = (dir / "payload.bin").u8string();
    payload.compress = false;
    files.push_back(payload);
    auto out = (dir / "out.xar").u8string();
    pkg::writeXar(files, out, 1700000000);
    auto x = readBytes(out);
    CHECK_EQ(x.substr(0, 4), std::string("xar!"));
    CHECK_EQ(be32At(x, 4), 0x001C0001u);  // header size 28, version 1
    uint64_t tocLength = uint64_t(be32At(x, 8)) << 32 | be32At(x, 12);
    CHECK_EQ(be32At(x, 24), 1u);  // SHA-1
    auto toc = zlibDecompress(x.substr(28, size_t(tocLength)));
    CHECK(toc.has_value());
    if (!toc) return;
    size_t heap = 28 + size_t(tocLength);
    CHECK(x.substr(heap, 20) == sha1Digest(x.substr(28, size_t(tocLength))));
    CHECK(toc->find("<creation-time>2023-11-14T22:13:20</creation-time>") != std::string::npos);
    CHECK(toc->find("<name>Main.pkg</name>") != std::string::npos);
    CHECK(toc->find("<type>directory</type>") != std::string::npos);
    // Distribution is compressed (zlib), the Payload stored; offsets follow the TOC checksum.
    CHECK(toc->find("<offset>20</offset>") != std::string::npos);
    CHECK(toc->find("<encoding style=\"application/x-gzip\"/>") != std::string::npos);
    CHECK(toc->find("<encoding style=\"application/octet-stream\"/>") != std::string::npos);
    CHECK(toc->find(sha1Hex(std::string(3000, 'p'))) != std::string::npos);
    CHECK(x.substr(x.size() - 3000) == std::string(3000, 'p'));
    CHECK_EQ(pkg::isoTime(0), std::string("1970-01-01T00:00:00"));
    CHECK_EQ(pkg::isoTime(951782400), std::string("2000-02-29T00:00:00"));
}

TEST(pkg_uninstaller) {
    ir::Package p;
    Diagnostics d;
    auto json = macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit",
        "installLocations": { "MacVST3Folder": "/Users/Shared/It's/VST3" }, "previousFeatures": { "Presets": [] } })");
    CHECK(ir::packageFromJson(json, fixtures(), p, d));
    p.product.name = "Unit & Co";
    pkg::Layout layout;
    CHECK(pkg::check(p, "pkg", layout, d));
    auto product = pkg::lower(p, layout, d);
    auto u = pkg::uninstaller(p, product);
    CHECK_EQ(u.title, std::string("Unit & Co (Uninstall)"));
    CHECK_EQ(u.packages.size(), size_t(1));
    if (u.packages.size() != 1) return;
    auto& c = u.packages[0];
    CHECK_EQ(c.identifier, std::string("com.example.unit.uninstaller"));
    CHECK(c.payload.empty());  // no payload: macOS keeps no receipt of it
    auto& script = c.postinstallData;
    CHECK(script.rfind("#!/bin/sh\n", 0) == 0);
    CHECK(script.find('\r') == std::string::npos);
    CHECK(script.find("ids='com.example.unit.vst3\ncom.example.unit.presets'\n") != std::string::npos);
    CHECK(script.find("\nhook=\n") != std::string::npos);
    CHECK(script.find("\nUsers/Shared/It'\\''s/VST3\n") != std::string::npos);  // quoted for the shell
    CHECK(pkg::packageInfo(u, c).find("<postinstall file=\"./postinstall\"/>") != std::string::npos);
    CHECK(pkg::packageInfo(u, c).find("<payload") == std::string::npos);
    for (auto& r : u.resources) CHECK(r.data.find("Unit &amp; Co") != std::string::npos);
    p.product.culture = "ja-JP";
    CHECK_EQ(pkg::uninstaller(p, product).title, std::string("Unit & Co (アンインストール)"));
    p.product.culture = "en-US";
    // The folders of macOS, the ones of installLocations and the folders above them stay; those of the product do not.
    auto shared = pkg::sharedFolders(p.macos.pkg.installLocations);
    auto has = [&](const std::string& f) { return std::find(shared.begin(), shared.end(), f) != shared.end(); };
    for (auto f : {"Library", "Library/Audio", "Library/Audio/Plug-Ins/VST3", "Library/Application Support/Avid", "Applications",
                   "Library/PrivilegedHelperTools", "usr/local", "Users", "Users/Shared/It's", "Users/Shared/It's/VST3"})
        CHECK(has(f));
    CHECK(!has("Users/Shared/It's/VST3/Unit.vst3"));
    CHECK(!has(""));
    CHECK(pkg::uninstallScript({"com.example.a"}, shared, true).find("\nhook=yes\n") != std::string::npos);
    CHECK(pkg::distribution(u).find("isFound") == std::string::npos && script.find("\neither=\n") != std::string::npos);
    {
        // For the computer or the home folder: it says where the product is.
        auto either = p;
        either.product.scope = ir::InstallScope::PerUserOrMachine;
        auto u2 = pkg::uninstaller(either, pkg::lower(either, layout, d));
        CHECK(u2.localSystem && u2.currentUserHome);
        CHECK(u2.packages[0].postinstallData.find("\neither=yes\n") != std::string::npos);
        auto xml = pkg::distribution(u2);
        CHECK(xml.find("<installation-check script=\"isFound()\"/>") != std::string::npos);
        CHECK(xml.find("var ids = [\"com.example.unit.vst3\", \"com.example.unit.presets\"];") != std::string::npos);
        CHECK(xml.find("Unit & Co is installed in your home folder only.") != std::string::npos);
        CHECK(xml.find("isNotOlder") == std::string::npos);  // it removes every release
    }
    // Nothing installed, nothing to uninstall.
    product.packages.clear();
    CHECK(pkg::uninstaller(p, product).packages.empty());
}

TEST(mac_pages_and_pictures) {
    auto dir = scratch("pages");
    writeBytes(dir / "page.rtfd/TXT.rtf", "{\\rtf1 page}");
    writeBytes(dir / "page.rtfd/b.png", "b");
    writeBytes(dir / "page.rtfd/a.png", "a");
    writeBytes(dir / "page.rtfd/.DS_Store", "x");
    writeBytes(dir / "empty.rtfd/a.png", "a");
    writeBytes(dir / "picture.html", "<p><IMG src='a.png'></p>");
    writeBytes(dir / "text.html", "<p>text</p>");
    auto with = [&](const std::string& key, const std::string& file) {
        return macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit", ")" + key + "\": \"" +
                                                             (dir / file).generic_u8string() + "\" }"));
    };
    auto m = with("welcome", "page.rtfd");
    CHECK(m.ok);
    CHECK(hasCode(with("readme", "empty.rtfd").diags, "KOMPOU1709"));  // no TXT.rtf
    CHECK(hasCode(with("background", "page.rtfd").diags, "KOMPOU1709"));  // a folder is no picture
    CHECK(hasCode(with("conclusion", "picture.html").diags, "KOMPOU1720"));
    CHECK(with("conclusion", "picture.html").ok);  // a warning
    CHECK(!hasCode(with("conclusion", "text.html").diags, "KOMPOU1720"));
    // The files of the .rtfd, in one order everywhere, without hidden ones.
    Diagnostics d;
    auto product = pkg::lower(m.pkg, m.layout, d);
    CHECK(pkg::distribution(product).find("<welcome file=\"welcome.rtfd\"/>") != std::string::npos);
    auto out = (dir / "out.pkg").u8string();
    CHECK(pkg::build(product, out, 0, d));
    auto x = readBytes(out);
    auto toc = zlibDecompress(x.substr(28, size_t(be32At(x, 12))));
    CHECK(toc.has_value());
    if (!toc) return;
    auto at = [&](const std::string& name) { return toc->find("<name>" + name + "</name>"); };
    CHECK(at("welcome.rtfd") != std::string::npos && at("TXT.rtf") < at("a.png") && at("a.png") < at("b.png") && at("b.png") != std::string::npos);
    CHECK(at(".DS_Store") == std::string::npos);

    // The background: a file, or its settings.
    auto background = [](const std::string& value) {
        return macCheck(macDefinition(macComponents(""), R"("pkg": { "identifier": "com.example.unit", "background": )" + value + " }"));
    };
    auto xml = [&](const MacChecked& c) { return pkg::distribution(pkg::lower(c.pkg, c.layout, d)); };
    CHECK(xml(background("\"hello.txt\"")).find("<background file=\"background.txt\" alignment=\"bottomleft\" scaling=\"proportional\"/>\n") != std::string::npos);
    CHECK(xml(background("\"hello.txt\"")).find("darkAqua") == std::string::npos);
    auto both = xml(background(R"({ "file": "hello.txt", "dark": "hello.txt", "alignment": "topleft", "scaling": "none" })"));
    CHECK(both.find("<background file=\"background.txt\" alignment=\"topleft\" scaling=\"none\"/>\n") != std::string::npos);
    CHECK(both.find("<background-darkAqua file=\"background-dark.txt\" alignment=\"topleft\" scaling=\"none\"/>\n") != std::string::npos);
    CHECK(hasCode(background("{}").diags, "KOMPOU0103"));
    CHECK(hasCode(background(R"({ "file": "hello.txt", "alignment": "middle" })").diags, "KOMPOU0105"));
    CHECK(hasCode(background(R"({ "file": "hello.txt", "dark": "no-such-file.png" })").diags, "KOMPOU1709"));
}

TEST(mac_languages) {
    CHECK_EQ(pkg::languageName("ja-JP", {}), std::string("ja"));
    CHECK_EQ(pkg::languageName("en-GB", {{"en", "en-US", {}}}), std::string("en-GB"));
    CHECK_EQ(pkg::languageName("zh-CN", {}), std::string("zh-Hans"));
    CHECK_EQ(pkg::languageName("zh-TW", {}), std::string("zh-Hant"));
    CHECK_EQ(pkg::languageName("sr-Latn-RS", {}), std::string("sr-Latn"));
    CHECK_EQ(pkg::stringsFile({"en", "en-US", {{"a \"b\" \\", "c\nd"}}}), std::string("\"a \\\"b\\\" \\\\\" = \"c\\nd\";\n"));

    std::vector<ir::Culture> cultures;
    Diagnostics dc;
    CHECK(ir::packageCultures(R"({ "macos": { "pkg": { "cultures": ["en-US", "hi-IN"] } } })", cultures, dc));
    CHECK_EQ(cultures.size(), size_t(2));
    CHECK(!ir::packageCultures(R"({ "macos": { "pkg": { "cultures": ["de-DE", "de-DE"] } } })", cultures, dc));
    CHECK(hasCode(dc, "KOMPOU1717"));

    // The title, a feature with the same name but another translation, and its description, which is empty in one language.
    auto definition = [](const std::string& name, const std::string& feature, const std::string& description, const std::string& readme) {
        return R"({ "product": { "name": ")" + name + R"(", "manufacturer": "Kompou tests", "version": "1.0.0", "scope": "perUserOrMachine",
            "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
          "majorUpgrade": { "downgradeErrorMessage": "[ProductName] < new" },
          "features": { "Main": { "title": ")" + feature + R"(", "description": ")" + description + R"(" } },
          "components": { "C": { "directory": "MacLibraryFolder", "feature": "Main", "file": "hello.txt" } },
          "macos": { "pkg": { "identifier": "com.example.unit", "welcome": "hello.txt", "readme": ")" + readme + R"(" } } })";
    };
    auto dir = scratch("languages");
    writeBytes(dir / "ja.txt", "ja");
    writeBytes(dir / "ja.html", "ja");
    auto m = macCheck(definition("Unit", "Unit", "", "hello.txt"));
    CHECK(m.ok);
    m.pkg.product.culture = "en-US";
    auto japanese = [&](const std::string& readme, std::vector<ir::LocUse> uses = {}) {
        ir::Translation t;
        ir::cultureFromName("ja-JP", t.culture);
        Diagnostics d;
        CHECK(ir::packageFromJson(definition("ユニット", "本体", "説明", (dir / readme).generic_u8string()), fixtures(), t.pkg, d));
        t.pkg.product.culture = t.culture.name;
        t.uses = std::move(uses);
        return t;
    };
    Diagnostics d;
    auto product = pkg::lower(m.pkg, m.layout, d);
    auto alone = pkg::distribution(product);
    pkg::localize(product, m.pkg, {}, {}, d);
    CHECK(pkg::distribution(product) == alone);  // one language: nothing changes
    pkg::localize(product, m.pkg, {}, {japanese("ja.txt")}, d);
    CHECK(!d.hasErrors());
    CHECK_EQ(product.languages.size(), size_t(2));
    if (product.languages.size() != 2) return;
    auto& en = product.languages[0].texts;
    auto& ja = product.languages[1].texts;
    CHECK_EQ(ja["Unit"], std::string("ユニット"));
    CHECK_EQ(ja["com.example.unit.main.title"], std::string("本体"));
    CHECK_EQ(en["com.example.unit.main.title"], std::string("Unit"));
    CHECK_EQ(ja["com.example.unit.main.description"], std::string("説明"));
    CHECK_EQ(en["com.example.unit.main.description"], std::string());
    CHECK_EQ(ja["Unit < new"], std::string("ユニット < new"));
    auto xml = pkg::distribution(product);
    CHECK(xml.find("<title>Unit</title>") != std::string::npos);
    CHECK(xml.find("title=\"com.example.unit.main.title\" description=\"com.example.unit.main.description\"") != std::string::npos);
    CHECK(xml.find("my.result.message = system.localizedString(\"Unit < new\");") != std::string::npos);
    CHECK(xml.find("<readme file=\"readme.txt\"/>") == xml.rfind("<readme "));  // once for all languages
    // The page that is the same in both languages is there once, the other one per language.
    std::vector<std::string> pages;
    for (auto& r : product.resources) pages.push_back(r.language + ":" + r.name);
    CHECK((pages == std::vector<std::string>{":welcome.txt", "en:readme.txt", "ja:readme.txt"}));

    auto u = pkg::uninstaller(m.pkg, product);
    CHECK_EQ(u.title, std::string("Unit (Uninstall)"));
    CHECK_EQ(u.languages.size(), size_t(2));
    if (u.languages.size() == 2) CHECK_EQ(u.languages[1].texts[u.title], std::string("ユニット (アンインストール)"));
    CHECK(pkg::distribution(u).find("computer ? system.localizedString(\"Unit is installed for all users") != std::string::npos);

    // What is installed and the type of a page must be the same.
    Diagnostics de;
    auto other = pkg::lower(m.pkg, m.layout, de);
    pkg::localize(other, m.pkg, {{"Folder", "definition.directories.A.name", "Unit"}, {"Name", "definition.product.name", "Unit"}},
                  {japanese("ja.html", {{"Folder", "definition.directories.A.name", "ユニット"}, {"Name", "definition.product.name", "ユニット"}})}, de);
    size_t installed = 0;
    for (auto& i : de.items) installed += i.code == "KOMPOU1718";
    CHECK_EQ(installed, size_t(1));
    CHECK(hasCode(de, "KOMPOU1719"));
    // A file of another language that is missing.
    Diagnostics df;
    auto missing = pkg::lower(m.pkg, m.layout, df);
    pkg::localize(missing, m.pkg, {}, {japanese("no-such-file.txt")}, df);
    CHECK(hasCode(df, "KOMPOU1709"));
}

// An upgrade and the uninstaller find what is installed by these ids, and others use the choices of the features with
// `installer -applyChoiceChangesXML`: they stay in 1.x (docs/macos.md#the-ids-of-the-choices).
TEST(mac_package_ids_are_frozen) {
    ir::Package p;
    Diagnostics d;
    CHECK(ir::packageFromJson(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "2.0.0", "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "D": { "parent": "MacApplicationSupportFolder", "name": "Unit" } },
      "features": { "Main": {}, "Sub_Part.One": { "parent": "Main" }, "VST3": {} },
      "components": { "M": { "directory": "D", "feature": "Main", "file": "hello.txt" },
                      "S": { "directory": "D", "feature": "Sub_Part.One", "files": [{ "source": "hello.txt", "name": "s.txt" }] },
                      "V": { "directory": "D", "feature": "VST3", "files": [{ "source": "hello.txt", "name": "v.txt" }] } },
      "macos": { "pkg": { "identifier": "com.Example.unit-x", "preinstall": "hello.txt", "postinstall": "hello.txt",
                          "previousFeatures": { "Old": ["VST3"] } } } })",
                              fixtures(), p, d));
    pkg::Layout layout;
    CHECK(pkg::check(p, "pkg", layout, d));
    auto product = pkg::lower(p, layout, d);
    CHECK_EQ(product.identifier, std::string("com.Example.unit-x"));
    std::vector<std::string> receipts, scripts, choices;  // a package without files leaves no receipt
    for (auto& c : product.packages) (c.payload.empty() ? scripts : receipts).push_back(c.identifier);
    CHECK((receipts == std::vector<std::string>{"com.Example.unit-x.main", "com.Example.unit-x.sub_part.one", "com.Example.unit-x.vst3"}));
    for (auto id : {"com.Example.unit-x.preinstall", "com.Example.unit-x.postinstall"}) CHECK(std::count(scripts.begin(), scripts.end(), id) == 1);
    std::function<void(const std::vector<pkg::Choice>&)> collect = [&](const std::vector<pkg::Choice>& level) {
        for (auto& c : level) {
            if (c.id.find('$') == std::string::npos) choices.push_back(c.id);  // those with a "$" may change
            collect(c.children);
        }
    };
    collect(product.choices);
    for (auto& id : receipts) CHECK(std::count(choices.begin(), choices.end(), id) == 1);
    auto u = pkg::uninstaller(p, product);
    CHECK_EQ(u.packages.size(), size_t(1));
    if (u.packages.empty()) return;
    CHECK_EQ(u.packages[0].identifier, std::string("com.Example.unit-x.uninstaller"));
    CHECK(u.packages[0].postinstallData.find("\nids='com.Example.unit-x.main\ncom.Example.unit-x.sub_part.one\ncom.Example.unit-x.vst3\n"
                                             "com.Example.unit-x.old'\n") != std::string::npos);
}

// The receipts have the identifiers of macos.pkg.packageIdentifiers wherever Kompou looks for them; the choices keep theirs.
TEST(pkg_package_identifiers) {
    auto m = macCheck(identifiersDefinition(R"("packageIdentifiers": { "One": "Tool One", "Old": "Tool.Old" }, "previousFeatures": { "Old": ["One"], "Older": [] })"));
    CHECK(m.ok);
    auto product = pkg::lower(m.pkg, m.layout, m.diags);
    std::string packages;
    for (auto& c : product.packages) packages += c.identifier + (c.previous.empty() ? "" : " removes " + c.previous) + " in " + c.fileName + "\n";
    CHECK_EQ(packages, std::string("Tool One-leftout in One-leftout.pkg\ncom.example.unit.two-leftout in Two-leftout.pkg\n"
                                   "Tool.Old-leftout in Old-leftout.pkg\nTool One in One.pkg\ncom.example.unit.two in Two.pkg\n"
                                   "Tool.Old-previous removes Tool.Old in Old-previous.pkg\n"
                                   "com.example.unit.older-previous removes com.example.unit.older in Older-previous.pkg\n"));
    const auto dist = pkg::distribution(product);
    auto has = [&](const std::string& part) { return dist.find(part) != std::string::npos; };
    CHECK(has("<choice id=\"com.example.unit.one\" ") && !has("<choice id=\"Tool"));
    CHECK(has("var packages = {\"com.example.unit.one\": \"Tool One\", \"com.example.unit.two\": \"com.example.unit.two\"};"));
    CHECK(has("var previousPackages = {\"com.example.unit.one\": [\"Tool.Old\"]};"));
    CHECK(has("leftOut(&apos;Tool One&apos;, [&apos;com.example.unit.one&apos;])"));
    CHECK(has("var ids = [\"Tool One\", \"com.example.unit.two\"];"));
    CHECK(pkg::uninstaller(m.pkg, product).packages[0].postinstallData.find("\nids='Tool One\ncom.example.unit.two\nTool.Old\ncom.example.unit.older'\n") != std::string::npos);
}

TEST(pkg_previous_features) {
    ir::Package p;
    Diagnostics d;
    CHECK(ir::packageFromJson(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "2.0.0", "scope": "perUserOrMachine",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "D": { "parent": "MacApplicationSupportFolder", "name": "Unit's" } },
      "features": { "Main": {}, "Sounds": {}, "More": { "parent": "Sounds", "level": 2 }, "A": {}, "B": {} },
      "components": { "Main": { "directory": "D", "feature": "Main", "file": "hello.txt" },
                      "Sounds": { "directory": "D", "feature": "Sounds", "files": [{ "source": "hello.txt", "name": "s.txt" }] },
                      "More": { "directory": "D", "feature": "More", "files": [{ "source": "hello.txt", "name": "m.txt" }] },
                      "A": { "directory": "D", "feature": "A", "files": [{ "source": "hello.txt", "name": "a.txt" }] },
                      "B": { "directory": "D", "feature": "B", "files": [{ "source": "hello.txt", "name": "b.txt" }] } },
      "macos": { "pkg": { "identifier": "com.example.unit", "postinstall": "hello.txt", "uninstaller": false,
        "previousFeatures": { "Legacy": [], "Presets": ["Sounds"], "Formats": ["A", "B"], "Tunes": ["Sounds"] } } } })",
                              fixtures(), p, d));
    pkg::Layout layout;
    CHECK(pkg::check(p, "pkg", layout, d));
    auto product = pkg::lower(p, layout, d);
    // What removes 5 features and 3 earlier ones when they are cleared, 5 features, 4 earlier ones, postinstall.
    CHECK_EQ(product.packages.size(), size_t(18));
    if (product.packages.size() != 18) return;
    auto& legacy = product.packages[13];  // after the features, before postinstall
    CHECK_EQ(legacy.identifier, std::string("com.example.unit.legacy-previous"));
    CHECK_EQ(legacy.fileName, std::string("Legacy-previous.pkg"));
    CHECK_EQ(legacy.previous, std::string("com.example.unit.legacy"));
    CHECK(legacy.payload.empty());  // no receipt
    CHECK_EQ(product.packages[17].identifier, std::string("com.example.unit.postinstall"));
    CHECK(pkg::packageInfo(product, legacy).find("<postinstall file=\"./postinstall\"/>") != std::string::npos);

    auto dist = pkg::distribution(product);
    auto has = [&](const std::string& part) { return dist.find(part) != std::string::npos; };
    // Sounds has a feature below it: its package is in a choice of its own.
    CHECK(has("var previousPackages = {\"com.example.unit.sounds$files\": [\"com.example.unit.presets\", \"com.example.unit.tunes\"], "
              "\"com.example.unit.a\": [\"com.example.unit.formats\"], \"com.example.unit.b\": [\"com.example.unit.formats\"]};"));
    CHECK(has("fileExistsAtPath(\"/private/var/db/receipts/\" + id + \".bom\")"));
    CHECK(has("fileExistsAtPath(system.env.HOME + \"/Library/Receipts/\" + id + \".bom\")"));
    // A removed feature always goes, another one only with all features that it became.
    CHECK(has("<choice id=\"com.example.unit.previous$1\" start_visible=\"false\" start_enabled=\"false\" start_selected=\"true\">"));
    CHECK(has("<choice id=\"com.example.unit.previous$2\" start_visible=\"false\" start_enabled=\"false\" start_selected=\"false\" "
              "selected=\"allSelected([&apos;com.example.unit.sounds$files&apos;])\">"));
    CHECK(has("selected=\"allSelected([&apos;com.example.unit.a&apos;, &apos;com.example.unit.b&apos;])\">"));
    // ... and before the files when the user clears one of these.
    CHECK(has("selected=\"leftOut(&apos;com.example.unit.formats&apos;, [&apos;com.example.unit.a&apos;, &apos;com.example.unit.b&apos;])\">"));
    CHECK(!has("leftOut(&apos;com.example.unit.legacy&apos;"));
    product.currentUserHome = false;
    dist = pkg::distribution(product);
    CHECK(has("/private/var/db/receipts/") && !has("/Library/Receipts/"));

    // The script keeps what the packages have when they are written, with the files that signing adds.
    product.packages[8].payload.push_back({"./Library/Application Support/Unit's/_CodeSignature", false, 0100644, 0, 0, {}, 1, {}});
    auto script = pkg::previousScript(product, legacy.previous);
    CHECK(script.find("\nname=upgrade\nfailed=0\nids='com.example.unit.legacy'\n") != std::string::npos);
    CHECK(script.find("\nLibrary/Application Support/Unit'\\''s/_CodeSignature\n") != std::string::npos);
    CHECK(script.find("\nLibrary/Application Support/Unit'\\''s/a.txt\n") != std::string::npos);
    CHECK(script.find("\nLibrary/Fonts\n") != std::string::npos);  // folders of macOS
    // The uninstaller removes them too, with the features of this release.
    CHECK(pkg::uninstaller(p, product).packages[0].postinstallData.find("com.example.unit.b\ncom.example.unit.legacy\n") != std::string::npos);
    CHECK(pkg::uninstallScript({"a"}, {}, false).find("\nname=uninstall\nfailed=1\n") != std::string::npos);

    // Without earlier features nothing of this is in the package.
    p.macos.pkg.previousFeatures.clear();
    product = pkg::lower(p, layout, d);
    CHECK_EQ(product.packages.size(), size_t(11));
    dist = pkg::distribution(product);
    CHECK(!has("previous"));
}

TEST(pkg_lower_and_xml) {
    CHECK_EQ(pkg::filePermissions(std::string("\xCF\xFA\xED\xFE\x0C\x00\x00\x01", 8)), 0755u);  // Mach-O 64, arm64
    CHECK_EQ(pkg::filePermissions(std::string("\xCA\xFE\xBA\xBE\x00\x00\x00\x02", 8)), 0755u);  // universal, 2 slices
    CHECK_EQ(pkg::filePermissions(std::string("\xCA\xFE\xBA\xBE\x00\x00\x00\x34", 8)), 0644u);  // a Java class
    CHECK_EQ(pkg::filePermissions("#!/bin/sh"), 0755u);
    CHECK_EQ(pkg::filePermissions("hello"), 0644u);

    auto m = macCheck(R"({
      "product": { "name": "Unit & Co", "manufacturer": "Kompou tests", "version": "1.2.3",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "APP": { "parent": "MacApplicationsFolder", "name": "Unit" },
                       "AU": { "parent": "MacComponentsFolder", "name": "Unit.component" } },
      "features": { "Main": { "title": "Unit", "allowAbsent": false },
                    "AU": { "parent": "Main", "title": "Audio Unit", "level": 2, "description": "The AU" },
                    "Hidden": { "display": "hidden" } },
      "components": { "App": { "directory": "APP", "feature": "Main", "file": "hello.txt" },
                      "Au": { "directory": "AU", "feature": "AU", "files": [{ "source": "hello.txt", "name": "Info.plist" }] } },
      "macos": { "pkg": { "identifier": "com.example.unit", "hostArchitectures": ["arm64"], "minimumSystemVersion": "12.0" } } })");
    CHECK(m.ok);
    ir::Package p;
    Diagnostics d;
    ir::packageFromJson(R"({
      "product": { "name": "Unit & Co", "manufacturer": "Kompou tests", "version": "1.2.3",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "APP": { "parent": "MacApplicationsFolder", "name": "Unit" },
                       "AU": { "parent": "MacComponentsFolder", "name": "Unit.component" } },
      "features": { "Main": { "title": "Unit", "allowAbsent": false },
                    "AU": { "parent": "Main", "title": "Audio Unit", "level": 2, "description": "The AU" },
                    "Hidden": { "display": "hidden" } },
      "components": { "App": { "directory": "APP", "feature": "Main", "file": "hello.txt" },
                      "Au": { "directory": "AU", "feature": "AU", "files": [{ "source": "hello.txt", "name": "Info.plist" }] } },
      "macos": { "pkg": { "identifier": "com.example.unit", "hostArchitectures": ["arm64"], "minimumSystemVersion": "12.0" } } })",
                        fixtures(), p, d);
    auto product = pkg::lower(p, m.layout, d);
    CHECK(!d.hasErrors());
    CHECK_EQ(product.packages.size(), size_t(3));
    if (product.packages.size() != 3) return;
    // AU can be cleared in an upgrade: a package without files removes it first.
    auto& leftOut = product.packages[0];
    CHECK_EQ(leftOut.identifier, std::string("com.example.unit.au-leftout"));
    CHECK_EQ(leftOut.fileName, std::string("AU-leftout.pkg"));
    CHECK(leftOut.payload.empty());
    CHECK(leftOut.preinstallData.find("\nname=upgrade\nfailed=0\nids='com.example.unit.au'\n") != std::string::npos);
    CHECK(leftOut.preinstallData.find("\nkept=''\n") != std::string::npos);
    CHECK(pkg::packageInfo(product, leftOut).find("<preinstall file=\"./preinstall\"/>") != std::string::npos);
    CHECK_EQ(product.choices.size(), size_t(3));
    if (product.choices.size() != 3) return;
    CHECK(product.choices[0].leftOut == "com.example.unit.au" && !product.choices[0].visible && !product.choices[0].enabled);
    CHECK(pkg::distribution(product).find("<choice id=\"com.example.unit.leftout$1\" start_visible=\"false\" start_enabled=\"false\" "
                                          "start_selected=\"false\" selected=\"leftOut(&apos;com.example.unit.au&apos;, [&apos;com.example.unit.au&apos;])\">") !=
          std::string::npos);
    product.choices.erase(product.choices.begin());  // the rest is about the features
    auto& main = product.packages[1];
    CHECK_EQ(main.identifier, std::string("com.example.unit.main"));
    CHECK_EQ(main.fileName, std::string("Main.pkg"));
    std::vector<std::string> paths;
    for (auto& item : main.payload) paths.push_back(item.path);
    CHECK((paths == std::vector<std::string>{".", "./Applications", "./Applications/Unit", "./Applications/Unit/hello.txt"}));
    CHECK_EQ(main.payload[1].mode, 040775u);  // /Applications: root:admin 0775
    CHECK_EQ(main.payload[1].gid, 80u);
    CHECK_EQ(main.payload[2].mode, 040755u);
    CHECK_EQ(main.payload[3].mode, 0100644u);
    CHECK_EQ(product.packages[2].payload.back().path, std::string("./Library/Audio/Plug-Ins/Components/Unit.component/Info.plist"));
    // Choices: Main (required) holds AU (not selected: level 2) and, in a hidden choice, its own package; Hidden is
    // invisible and has no package.
    CHECK_EQ(product.choices.size(), size_t(2));
    CHECK(!product.choices[0].enabled && product.choices[0].selected);
    CHECK(product.choices[0].packages.empty());
    CHECK_EQ(product.choices[0].children.size(), size_t(2));
    if (product.choices[0].children.size() != 2) return;
    auto& files = product.choices[0].children[0];
    CHECK_EQ(files.id, std::string("com.example.unit.main$files"));
    CHECK(files.selected && !files.enabled && !files.visible && files.ofFeature);
    CHECK((files.packages == std::vector<std::string>{"com.example.unit.main"}));
    CHECK((files.neededBy == std::vector<std::string>{"com.example.unit.au"}));
    CHECK(!product.choices[0].children[1].selected && product.choices[0].children[1].enabled);
    CHECK(!product.choices[1].visible && product.choices[1].packages.empty());

    auto dist = pkg::distribution(product);
    for (auto part : {"<title>Unit &amp; Co</title>", "customize=\"allow\"", "hostArchitectures=\"arm64\"",
                      "enable_localSystem=\"true\"", "<os-version min=\"12.0\"/>",
                      "<line choice=\"com.example.unit.main\">", "<line choice=\"com.example.unit.au\"/>",
                      "description=\"The AU\"", ">#Main.pkg</pkg-ref>", "<product id=\"com.example.unit\" version=\"1.2.3\"/>"})
        CHECK(dist.find(part) != std::string::npos);
    // AU, which the user can change, starts as it is installed; Main is required.
    auto startOf = [](const std::string& xml, const std::string& id) {
        auto at = xml.find("<choice id=\"" + id + "\"");
        if (at == std::string::npos) return std::string("no choice");
        at = xml.find("start_selected=\"", at) + 16;
        return xml.substr(at, xml.find('"', at) - at);
    };
    CHECK_EQ(startOf(dist, "com.example.unit.main$files"), std::string("true"));
    CHECK_EQ(startOf(dist, "com.example.unit.au"), std::string("startSelected(false)"));
    CHECK(dist.find("var packages = {\"com.example.unit.main$files\": \"com.example.unit.main\", \"com.example.unit.au\": "
                    "\"com.example.unit.au\"};") != std::string::npos);
    CHECK(dist.find(" selected=\"") == std::string::npos);    // a required feature does not depend on the one below it
    CHECK(dist.find("/Library/Receipts/") == std::string::npos);  // only for the home folder
    {
        // A feature that the user can change: its files are changed with it, and needed by the feature below it.
        auto changeable = product;
        changeable.choices[0].enabled = changeable.choices[0].children[0].enabled = true;
        changeable.currentUserHome = true;
        pkg::followInstalled(changeable.choices);
        auto xml = pkg::distribution(changeable);
        CHECK_EQ(startOf(xml, "com.example.unit.main$files"), std::string("startSelected(true)"));
        CHECK(xml.find(" selected=\"selectedWith([&apos;com.example.unit.au&apos;])\"") != std::string::npos);
        CHECK(xml.find("/Library/Receipts/") != std::string::npos);
        // One that the user cannot change and that is not selected: only the feature below it brings it.
        changeable.choices[0].children[0].enabled = changeable.choices[0].children[0].selected = false;
        pkg::followInstalled(changeable.choices);
        xml = pkg::distribution(changeable);
        CHECK_EQ(startOf(xml, "com.example.unit.main$files"), std::string("false"));
        CHECK(xml.find(" selected=\"selectedWith([") != std::string::npos);
    }
    {
        // A hidden choice: selected by default, it always installs; else it stays as it is installed.
        auto hidden = product;
        hidden.choices[0].children[1].visible = false;
        pkg::followInstalled(hidden.choices);
        CHECK_EQ(startOf(pkg::distribution(hidden), "com.example.unit.au"), std::string("startSelected(false)"));
        hidden.choices[0].children[1].selected = true;
        pkg::followInstalled(hidden.choices);
        auto all = pkg::distribution(hidden);
        CHECK_EQ(startOf(all, "com.example.unit.au"), std::string("true"));
        CHECK(all.find("startSelected") == std::string::npos && all.find("leftOut") == std::string::npos);
        hidden.newerMessage.clear();
        CHECK(pkg::distribution(hidden).find("<script>") == std::string::npos);
        // One visible choice: there is nothing to customize.
        hidden.choices[0].enabled = hidden.choices[0].children[0].enabled = true;
        pkg::followInstalled(hidden.choices);
        CHECK_EQ(startOf(pkg::distribution(hidden), "com.example.unit.main$files"), std::string("true"));
    }
    // A newer release that is installed stays, unless majorUpgrade says otherwise.
    CHECK(dist.find("<installation-check script=\"isNotOlder()\"/>") != std::string::npos);
    CHECK(dist.find("var ids = [\"com.example.unit.au\", \"com.example.unit.main\"];\n    var folders = [\"/private/var/db/receipts/\"];") != std::string::npos);
    CHECK(dist.find("system.compareVersions(receipt.PackageVersion, \"1.2.3\") <= 0") != std::string::npos);
    CHECK(dist.find("my.result.message = \"A newer version of Unit & Co is already installed.\";") != std::string::npos);
    {
        auto with = p;
        with.product.scope = ir::InstallScope::PerUserOrMachine;
        with.majorUpgrade.downgradeErrorMessage = "\"[ProductName]\" \\ [ProductVersion]\n]]>";
        auto xml = pkg::distribution(pkg::lower(with, m.layout, d));
        CHECK(xml.find("my.result.message = \"\\\"Unit & Co\\\" \\\\ 1.2.3\\n]]\\x3E\";") != std::string::npos);
        CHECK(xml.find("[\"/private/var/db/receipts/\", system.env.HOME + \"/Library/Receipts/\"]") != std::string::npos);
        auto expectNoCheck = [&] {
            CHECK(pkg::lower(with, m.layout, d).newerMessage.empty());
            CHECK(pkg::distribution(pkg::lower(with, m.layout, d)).find("isNotOlder") == std::string::npos);
        };
        with.majorUpgrade.downgradeErrorMessage.clear();
        expectNoCheck();
        with.majorUpgrade = {};
        with.majorUpgrade.allowDowngrades = true;
        expectNoCheck();
        with.majorUpgrade = {};
        with.majorUpgrade.enabled = false;
        expectNoCheck();
    }
    auto info = pkg::packageInfo(product, main);
    for (auto part : {"identifier=\"com.example.unit.main\"", "install-location=\"/\"", "auth=\"root\"",
                      "overwrite-permissions=\"false\"", "<payload numberOfFiles=\"4\" installKBytes=\"4\"/>"})
        CHECK(info.find(part) != std::string::npos);

    // Two files to one path in a package (KOMPOU4102).
    ir::Package twice;
    Diagnostics d2;
    ir::packageFromJson(macDefinition(R"(, "components": { "A": { "directory": "CONTENTS", "feature": "VST3", "file": "hello.txt" },
        "B": { "directory": "CONTENTS", "feature": "VST3", "files": [{ "source": "qword.reg", "name": "hello.txt" }] } })"),
                        fixtures(), twice, d2);
    pkg::Layout layout;
    pkg::check(twice, "pkg", layout, d2);
    pkg::lower(twice, layout, d2);
    CHECK(hasCode(d2, "KOMPOU4102"));
}

TEST(pkg_build_product_archive) {
    auto dir = scratch("pkg");
    writeBytes(dir / "bin" / "tool", std::string("\xCF\xFA\xED\xFE\x07\x00\x00\x01", 8) + std::string(100, 'm'));
    writeBytes(dir / "pre.sh", "#!/bin/sh\nexit 0\n");
    auto json = [&](const std::string& scripts) {
        return R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "features": { "Tools": { "title": "Tools" } },
      "components": { "Tool": { "directory": "MacUsrLocalBinFolder", "feature": "Tools", "file": ")" +
               (dir / "bin" / "tool").generic_u8string() + R"(" } },
      "macos": { "pkg": { "identifier": "com.example.unit")" + scripts + R"( } } })";
    };
    auto m = macCheck(json(R"(, "preinstall": ")" + (dir / "pre.sh").generic_u8string() + "\""));
    CHECK(m.ok);
    ir::Package p;
    Diagnostics d;
    ir::packageFromJson(json(R"(, "preinstall": ")" + (dir / "pre.sh").generic_u8string() + "\""), fixtures(), p, d);
    auto product = pkg::lower(p, m.layout, d);
    product.generator = "Kompou unit test";  // not the version, which changes
    auto out = (dir / "unit.pkg").u8string();
    CHECK(pkg::build(product, out, 1700000000, d));
    auto first = readBytes(out);
    CHECK(pkg::build(product, out, 1700000000, d));
    CHECK(readBytes(out) == first);  // the same bytes every time
    // ... and on every system: the port runs this test on macOS and Linux. A change of the format
    // changes the digest; check the package on macOS (installer, pkgutil) before updating it.
    CHECK_EQ(sha1Hex(first), std::string("e098b986404a0ec30176b830ec887edbb7f58247"));
    CHECK(!std::filesystem::exists(out + ".partial"));
    auto tocLength = size_t(be32At(first, 12));
    auto toc = zlibDecompress(first.substr(28, tocLength));
    CHECK(toc.has_value());
    if (toc) {
        for (auto name : {"<name>Distribution</name>", "<name>preinstall.pkg</name>", "<name>Tools.pkg</name>", "<name>Bom</name>",
                          "<name>Payload</name>", "<name>Scripts</name>", "<name>PackageInfo</name>"})
            CHECK(toc->find(name) != std::string::npos);
    }
    // An output folder that does not exist (KOMPOU4103).
    Diagnostics bad;
    CHECK(!pkg::build(product, (dir / "no-such-folder" / "x.pkg").u8string(), 0, bad));
    CHECK(hasCode(bad, "KOMPOU4103"));

    // Scripts with CR LF (KOMPOU1712); two packages with one identifier (KOMPOU1710).
    writeBytes(dir / "crlf.sh", "#!/bin/sh\r\nexit 0\r\n");
    CHECK(hasCode(macCheck(json(R"(, "postinstall": ")" + (dir / "crlf.sh").generic_u8string() + "\"")).diags, "KOMPOU1712"));
    auto clash = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "features": { "Main": {}, "MAIN": {}, "PreInstall": {} },
      "macos": { "pkg": { "identifier": "com.example.unit", "preinstall": ")" + (dir / "pre.sh").generic_u8string() + R"(" } } })");
    size_t clashes = 0;
    for (auto& i : clash.diags.items) clashes += i.code == "KOMPOU1710";
    CHECK_EQ(clashes, size_t(2));
    // Ids that the installer's JavaScript cannot take (KOMPOU1020) or tell apart (KOMPOU1710).
    auto features = [](const std::string& f) {
        return macCheck(R"({ "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0",
                   "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "features": { )" + f + R"( }, "macos": { "pkg": { "identifier": "com.example.unit" } } })").diags;
    };
    for (auto id : {"A B", "A-B", "A$files", "\u00e9"}) CHECK(hasCode(features("\"" + std::string(id) + "\": {}"), "KOMPOU1020"));
    CHECK(hasCode(features(R"("Fx.Vst": {}, "fx_vst": {})"), "KOMPOU1710"));
    auto distinct = features(R"("Fx.Vst": {}, "Fx.Clap": {}, "_fx2": {})");
    CHECK(!hasCode(distinct, "KOMPOU1020") && !hasCode(distinct, "KOMPOU1710"));
    // A source that is a symbolic link, where the system lets a test make one: packaged as a link, when it leads to
    // something in the package, else KOMPOU1711.
    auto links = dir / "links";
    writeBytes(links / "A" / "lib", "library");
    std::error_code ec;
    std::filesystem::create_directory_symlink("A", links / "Current", ec);
    if (!ec) {
        auto make = [&](const std::string& name, const std::filesystem::path& target) { std::filesystem::create_symlink(target, links / name); };
        make("lib", std::filesystem::path("Current") / "lib");
        make("missing", "B");
        make("absolute", links / "A" / "lib");
        make("up", "..");
        make("circle", "circle");
        make("through", std::filesystem::path("lib") / "x");
        // The messages for the links of these files, next to A/lib and Current.
        auto lowered = [&](const std::vector<std::string>& names, pkg::Product* out = nullptr) {
            std::string files;
            for (auto& n : names) files += std::string(files.empty() ? "" : ", ") + "{ \"source\": \"" + (links / n).generic_u8string() + "\" }";
            auto m = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "TOP": { "parent": "MacLibraryFolder", "name": "Unit" }, "A": { "parent": "TOP", "name": "A" } },
      "features": { "Main": {} },
      "components": { "Lib": { "directory": "A", "feature": "Main", "file": ")" + (links / "A" / "lib").generic_u8string() + R"(" },
                      "Links": { "directory": "TOP", "feature": "Main", "files": [)" + files + R"(] } },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
            CHECK(m.ok);
            Diagnostics dl;
            auto p = pkg::lower(m.pkg, m.layout, dl);
            if (out) *out = p;
            std::string text;
            for (auto& i : dl.items) text += i.code + " " + i.message + "\n";
            return text;
        };
        pkg::Product product2;
        CHECK_EQ(lowered({"Current", "lib"}, &product2), std::string());
        size_t found = 0;
        for (auto& i : product2.packages[0].payload) {
            if (i.path == "./Library/Unit/Current") {
                ++found;
                CHECK(i.link == "A" && i.mode == 0120755 && i.size == 1 && !i.directory);
            }
            if (i.path == "./Library/Unit/lib") {
                ++found;
                CHECK(i.link == "Current/lib" && i.mode == 0120755 && i.size == 11);
            }
        }
        CHECK_EQ(found, size_t(2));
        for (auto [name, why] : {std::pair{"lib", "Current/lib, which is not in the package"}, {"missing", "B, which is not in the package"},
                                 {"absolute", "an absolute path"}, {"up", "a folder that the link itself is in"},
                                 {"circle", "which is not in the package"}, {"through", "lib/x, which is not in the package"}}) {
            auto text = lowered({name});
            CHECK(text.find("KOMPOU1711") == 0 && text.find(why) != std::string::npos);
        }
    }
}

TEST(pkg_equal_names) {
    using pkg::caseKey;
    using pkg::spellingKey;
    const std::string composed = "Caf\xC3\xA9", apart = "Cafe\xCC\x81";  // é as one character, and as e with an accent
    CHECK(spellingKey(composed) == spellingKey(apart));
    CHECK(spellingKey("\xE3\x83\x97") == spellingKey("\xE3\x83\x95\xE3\x82\x9A"));  // プ
    CHECK(spellingKey("\xED\x95\x9C") == spellingKey("\xE1\x84\x92\xE1\x85\xA1\xE1\x86\xAB"));  // 한
    CHECK(spellingKey("a\xCC\xA3\xCC\x87") == spellingKey("a\xCC\x87\xCC\xA3"));  // two marks, in either order
    CHECK(spellingKey("a") != spellingKey("A"));
    CHECK(caseKey("CAF\xC3\x89/a.TXT") == caseKey("cafe\xCC\x81/A.txt"));
    CHECK(caseKey("stra\xC3\x9F" "e") == caseKey("STRASSE"));
    CHECK(caseKey("\xFF") != caseKey("\xC3\xBF") && caseKey("a\xFF" "b") == caseKey("A\xFF" "B"));  // not UTF-8
    CHECK(caseKey("a") != caseKey("\xC3\xA1"));

    auto dir = scratch("names");
    writeBytes(dir / "one.txt", "1");
    writeBytes(dir / "two.txt", "2");
    writeBytes(dir / "same.txt", "1");
    // "<code> <message>" of each diagnostic for components { name: [directory, feature, source, name of the file] }.
    auto lowered = [&](const std::vector<std::vector<std::string>>& files, const std::string& more = "") {
        std::string components;
        for (size_t i = 0; i < files.size(); ++i)
            components += std::string(i ? ", " : "") + "\"C" + std::to_string(i) + "\": { \"directory\": \"" + files[i][0] + "\", \"feature\": \"" +
                          files[i][1] + "\", \"files\": [{ \"source\": \"" + (dir / std::filesystem::u8path(files[i][2])).generic_u8string() +
                          "\", \"name\": \"" + files[i][3] + "\" }] }";
        auto m = macCheck(R"({
      "product": { "name": "Unit", "manufacturer": "Kompou tests", "version": "1.0.0", "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
      "directories": { "TOP": { "parent": "MacLibraryFolder", "name": "Unit" }, "SUB": { "parent": "TOP", "name": "Sub" },
                       "SUB2": { "parent": "TOP", "name": "sub" })" + more + R"( },
      "features": { "Main": {}, "Extra": {} },
      "components": { )" + components + R"( },
      "macos": { "pkg": { "identifier": "com.example.unit" } } })");
        CHECK(m.ok);
        Diagnostics d;
        pkg::lower(m.pkg, m.layout, d);
        std::string text;
        for (auto& i : d.items) text += i.code + " " + i.message + "\n";
        return text;
    };
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "A.txt"}, {"SUB", "Main", "two.txt", "a.txt"}}), std::string());
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "A.txt"}, {"TOP", "Main", "two.txt", "a.txt"}}),
             std::string("KOMPOU4102 two entries install to /Library/Unit/A.txt and /Library/Unit/a.txt, which are the same to a Mac\n"));
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", composed}, {"TOP", "Main", "two.txt", apart}}),
             "KOMPOU4102 two entries install to /Library/Unit/" + composed + " and /Library/Unit/" + apart + ", which are the same to a Mac\n");
    // Two spellings of a folder: once, not again for the files in it.
    CHECK_EQ(lowered({{"SUB", "Main", "one.txt", "a.txt"}, {"SUB2", "Main", "two.txt", "A.txt"}}),
             std::string("KOMPOU4102 two entries install to /Library/Unit/Sub and /Library/Unit/sub, which are the same to a Mac\n"));
    // A file where another component has a folder.
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "Sub"}, {"SUB", "Main", "two.txt", "a.txt"}}),
             std::string("KOMPOU4102 two entries install to /Library/Unit/Sub\n"));
    // Two features (KOMPOU4107): the same file is no problem, whatever it is called on the build machine.
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "A.txt"}, {"TOP", "Extra", "same.txt", "A.txt"}}), std::string());
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "A.txt"}, {"TOP", "Extra", "two.txt", "A.txt"}}),
             std::string("KOMPOU4107 features 'Main' and 'Extra' install different files to /Library/Unit/A.txt\n"));
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "A.txt"}, {"TOP", "Extra", "one.txt", "a.txt"}}),
             std::string("KOMPOU4107 features 'Main' and 'Extra' install /Library/Unit/A.txt and /Library/Unit/a.txt, which are the same to a Mac\n"));
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "Sub"}, {"SUB", "Extra", "two.txt", "a.txt"}}),
             std::string("KOMPOU4107 features 'Main' and 'Extra' install a file and a folder to /Library/Unit/Sub\n"));

    // What was a symbolic link (KOMPOU1715): a text file that names something next to it, and a copy of a framework.
    writeBytes(dir / "link.txt", "libfoo.1.dylib");
    writeBytes(dir / "other.txt", "libbar.dylib");
    CHECK(lowered({{"TOP", "Main", "one.txt", "libfoo.1.dylib"}, {"TOP", "Main", "link.txt", "libfoo.dylib"}})
              .find("link.txt is a text file that names /Library/Unit/libfoo.1.dylib: a symbolic link that Git wrote as text") != std::string::npos);
    CHECK_EQ(lowered({{"TOP", "Main", "one.txt", "libfoo.1.dylib"}, {"TOP", "Main", "other.txt", "libfoo.dylib"},
                      {"TOP", "Main", "link.txt", "readme.txt"}}), std::string());
    const std::string framework = R"(, "FW": { "parent": "TOP", "name": "Fx.framework" }, "VERSIONS": { "parent": "FW", "name": "Versions" },
                       "CURRENT": { "parent": "VERSIONS", "name": "Current" }, "A": { "parent": "VERSIONS", "name": "A" })";
    CHECK_EQ(lowered({{"A", "Main", "one.txt", "Fx"}}, framework), std::string());
    CHECK_EQ(lowered({{"A", "Main", "one.txt", "Fx"}, {"CURRENT", "Main", "one.txt", "Fx"}}, framework),
             std::string("KOMPOU1715 /Library/Unit/Fx.framework/Versions/Current is a folder, not the symbolic link that a framework has there\n"));

    // Links to a name with another spelling lead there on every Mac, in another case only on some (KOMPOU1711).
    std::error_code ec;
    std::filesystem::create_symlink(std::filesystem::u8path(apart), dir / "spelling", ec);
    if (!ec) {
        std::filesystem::create_symlink(std::filesystem::u8path("sub/Name.txt"), dir / "case");
        CHECK_EQ(lowered({{"TOP", "Main", "one.txt", composed}, {"TOP", "Main", "spelling", "link"}}), std::string());
        auto text = lowered({{"SUB", "Main", "one.txt", "Name.txt"}, {"TOP", "Main", "case", "link"}});
        CHECK(text.find("KOMPOU1711") == 0 &&
              text.find("points to sub/Name.txt, but the package has /Library/Unit/Sub, in other upper and lower case") != std::string::npos);
    }
}

uint16_t be16At(const std::string& s, size_t at) { return uint16_t(uint8_t(s[at]) << 8 | uint8_t(s[at + 1])); }

TEST(dmg_hfs_names) {
    using dmg::hfsName;
    CHECK(hfsName("Synth.pkg") == u"Synth.pkg");
    CHECK(hfsName("a:b") == u"a/b");                                  // the Finder's ':' is '/' on HFS+
    CHECK(hfsName("\xE3\x81\x8C") == std::u16string({0x304B, 0x3099}));  // が: か and the voiced mark
    CHECK(hfsName("\xC3\x85") == std::u16string({0x0041, 0x030A}));      // Å
    CHECK(hfsName("\xE1\xB9\xA9") == std::u16string({0x0073, 0x0323, 0x0307}));  // ṩ, fully decomposed
    CHECK(hfsName("\xED\x95\x9C") == std::u16string({0x1112, 0x1161, 0x11AB}));  // 한 (Hangul)
    CHECK(hfsName("\xE2\x84\xA6") == std::u16string({0x2126}));          // Ω (U+2126) is not decomposed on HFS+
    CHECK(hfsName("\xEF\xA4\x80") == std::u16string({0xF900}));          // nor the CJK compatibility ideographs
    CHECK(hfsName("\xF0\x9F\x8E\xB9") == std::u16string({0xD83C, 0xDFB9}));  // 🎹: a surrogate pair
    CHECK(hfsName("a\xFF" "b") == std::u16string({u'a', 0xFFFD, u'b'}));
    CHECK(hfsName("\xC0\xAF") == std::u16string({0xFFFD, 0xFFFD}));       // an overlong form
    CHECK_EQ(dmg::hfsTime(0), 2082844800u);
}

TEST(dmg_hfs_volume) {
    auto dir = scratch("hfs");
    writeBytes(dir / "back.png", std::string(5000, 'b'));
    dmg::HfsVolume v;
    v.name = "Unit \xE3\x82\xAE\xE3\x82\xBF\xE3\x83\xBC";  // Unit ギター
    v.time = 1700000000;
    v.items = {{"Unit Synth.pkg", false, 0644, "", std::string(10000, 'p')},
               {".background", true, 0755, "", "", true},
               {".background/back.png", false, 0644, (dir / "back.png").u8string()},
               {"Read Me.txt", false, 0644, "", "hello"},
               {"empty", false, 0644, "", ""},
               {".DS_Store", false, 0644, "", "ds", true}};
    for (int i = 0; i < 300; ++i) v.items.push_back({"many/f" + std::to_string(1000 + i), false, 0644, "", "x"});
    v.items.push_back({"many", true, 0755});
    auto ids = dmg::hfsCatalogIds(v);
    // By path: .DS_Store, .background, .background/back.png, Read Me.txt, Unit Synth.pkg, empty, many, many/...
    CHECK_EQ(ids[".DS_Store"], 16u);
    CHECK_EQ(ids[".background"], 17u);
    CHECK_EQ(ids[".background/back.png"], 18u);
    CHECK_EQ(ids["Unit Synth.pkg"], 20u);
    CHECK_EQ(ids["many/f1299"], 22u + 300u);
    auto out = (dir / "volume.img").u8string();
    Diagnostics d;
    CHECK(dmg::writeHfs(v, out, d));
    auto img = readBytes(out);
    CHECK_EQ(img.size() % 4096, size_t(0));
    CHECK_EQ(be16At(img, 1024), 0x4858);  // "HX"
    CHECK_EQ(be16At(img, 1026), 5);
    CHECK_EQ(uint64_t(be32At(img, 1024 + 44)) * 4096, uint64_t(img.size()));
    CHECK(img.substr(1024, 512) == img.substr(img.size() - 1024, 512));  // the alternate volume header
    CHECK_EQ(be32At(img, 1024 + 32), 305u);  // files
    CHECK_EQ(be32At(img, 1024 + 36), 2u);    // folders, without the root
    CHECK_EQ(be32At(img, 1024 + 88), 2u);    // finderInfo[2]: open the root folder
    // Walk the leaves of the catalog: keys in order, the names decomposed.
    uint32_t catalogStart = be32At(img, 1024 + 272 + 16);
    std::string header = img.substr(size_t(catalogStart) * 4096, 4096);
    CHECK_EQ(int(header[8]), 1);  // a header node
    CHECK_EQ(uint8_t(header[14 + 37]), 0xBC);  // binary compare
    uint32_t depth = be16At(header, 14), leafRecords = be32At(header, 14 + 6), nodeNo = be32At(header, 14 + 10);
    CHECK(depth >= 2);  // 300 files need more than one leaf
    std::vector<std::pair<uint32_t, std::u16string>> keys;
    size_t threads = 0;
    while (nodeNo) {
        std::string node = img.substr(size_t(catalogStart + nodeNo) * 4096, 4096);
        CHECK_EQ(int(int8_t(node[8])), -1);
        for (uint16_t r = 0; r < be16At(node, 10); ++r) {
            size_t at = be16At(node, 4096 - 2 * (r + 1));
            uint16_t len = be16At(node, at + 6);
            std::u16string name;
            for (uint16_t k = 0; k < len; ++k) name += char16_t(be16At(node, at + 8 + 2 * k));
            keys.push_back({be32At(node, at + 2), name});
            uint16_t type = be16At(node, at + 2 + be16At(node, at));
            threads += type == 3 || type == 4;
        }
        nodeNo = be32At(node, 0);
    }
    CHECK_EQ(keys.size(), size_t(leafRecords));
    CHECK_EQ(threads, keys.size() / 2);
    CHECK(std::is_sorted(keys.begin(), keys.end()));
    CHECK(keys[0] == std::make_pair(1u, std::u16string(u"Unit \u30AD\u3099\u30BF\u30FC")));  // the root folder, ギ decomposed
    CHECK(keys[1] == std::make_pair(2u, std::u16string()));  // its thread
    CHECK(keys[2].second == u".DS_Store" && keys[3].second == u".background");  // binary order: 'D' before 'b'
    // The same volume, the same bytes.
    auto again = (dir / "again.img").u8string();
    CHECK(dmg::writeHfs(v, again, d));
    CHECK(readBytes(again) == img);
    // A folder that is not listed.
    dmg::HfsVolume bad = v;
    bad.items.push_back({"nowhere/x", false, 0644, "", "x"});
    bool threw = false;
    try {
        dmg::hfsCatalogIds(bad);
    } catch (const std::invalid_argument&) {
        threw = true;
    }
    CHECK(threw);
    // A source file that cannot be read.
    dmg::HfsVolume missing = v;
    missing.items.push_back({"gone.txt", false, 0644, (dir / "no-such-file.txt").u8string()});
    Diagnostics dm;
    CHECK(!dmg::writeHfs(missing, (dir / "missing.img").u8string(), dm));
    CHECK(hasCode(dm, "KOMPOU4105"));
}

std::string base64Decode(const std::string& in) {
    std::string out;
    uint32_t v = 0;
    int bits = 0;
    for (char c : in) {
        int x = c >= 'A' && c <= 'Z' ? c - 'A' : c >= 'a' && c <= 'z' ? c - 'a' + 26 : c >= '0' && c <= '9' ? c - '0' + 52
              : c == '+' ? 62 : c == '/' ? 63 : -1;
        if (x < 0) continue;
        v = v << 6 | uint32_t(x);
        bits += 6;
        if (bits >= 8) {
            bits -= 8;
            out += char((v >> bits) & 0xFF);
        }
    }
    return out;
}

uint64_t be64At(const std::string& s, size_t at) { return uint64_t(be32At(s, at)) << 32 | be32At(s, at + 4); }

/// The raw image of a UDZO image, read as a reader of the format would; "" when something does not add up.
std::string readUdzo(const std::string& dmgBytes, std::string* why) {
    auto fail = [&](const std::string& w) {
        *why = w;
        return std::string();
    };
    if (dmgBytes.size() < 512) return fail("too short");
    std::string koly = dmgBytes.substr(dmgBytes.size() - 512);
    if (koly.substr(0, 4) != "koly" || be32At(koly, 4) != 4 || be32At(koly, 8) != 512) return fail("koly");
    uint64_t dataLength = be64At(koly, 32), xmlOffset = be64At(koly, 216), xmlLength = be64At(koly, 224);
    if (xmlOffset + xmlLength + 512 != dmgBytes.size()) return fail("the XML is not before koly");
    if (crc32(dmgBytes.substr(0, size_t(dataLength))) != be32At(koly, 88)) return fail("the data fork checksum");
    std::string xml = dmgBytes.substr(size_t(xmlOffset), size_t(xmlLength));
    size_t blkx = xml.find("<key>blkx</key>");
    size_t data = xml.find("<data>", blkx), end = xml.find("</data>", data);
    std::string mish = base64Decode(xml.substr(data + 6, end - data - 6));
    if (mish.substr(0, 4) != "mish") return fail("mish");
    uint64_t sectors = be64At(mish, 16);
    if (sectors != be64At(koly, 492)) return fail("sectors");
    std::string raw;
    uint32_t n = be32At(mish, 200);
    for (uint32_t i = 0; i < n; ++i) {
        size_t o = 204 + 40 * size_t(i);
        uint32_t type = be32At(mish, o);
        uint64_t sector = be64At(mish, o + 8), count = be64At(mish, o + 16), off = be64At(mish, o + 24), len = be64At(mish, o + 32);
        if (type == 0xFFFFFFFF) break;
        if (sector * 512 != raw.size()) return fail("a gap at sector " + std::to_string(sector));
        std::string chunk = dmgBytes.substr(size_t(off), size_t(len));
        if (type == 0) chunk = std::string(size_t(count) * 512, '\0');
        else if (type == 0x80000005) chunk = zlibDecompress(chunk).value_or("?");
        else if (type != 1) return fail("type " + std::to_string(type));
        if (chunk.size() != count * 512) return fail("the size of chunk " + std::to_string(i));
        raw += chunk;
    }
    if (raw.size() != sectors * 512) return fail("the sectors");
    if (crc32(raw) != be32At(mish, 72)) return fail("the partition checksum");
    std::string partition(4, '\0');
    for (int k = 0; k < 4; ++k) partition[k] = mish[72 + k];
    if (crc32(partition) != be32At(koly, 360)) return fail("the master checksum");
    return raw;
}

TEST(dmg_udif) {
    auto dir = scratch("udif");
    // Compressible text, random bytes (stored), zeros (left out), and a last chunk that is short.
    std::string raw = std::string(300 * 1024, 'k');
    uint32_t x = 12345;
    for (int i = 0; i < 300 * 1024; ++i) {
        x = x * 1103515245 + 12345;
        raw += char(x >> 16);
    }
    raw += std::string(1024 * 1024, '\0');
    raw += std::string(512 * 3, 'e');
    writeBytes(dir / "raw.img", raw);
    Diagnostics d;
    CHECK(dmg::writeUdzo((dir / "raw.img").u8string(), (dir / "x.dmg").u8string(), d));
    auto img = readBytes(dir / "x.dmg");
    std::string why;
    CHECK(readUdzo(img, &why) == raw);
    if (!why.empty()) std::fprintf(stderr, "  readUdzo: %s\n", why.c_str());
    CHECK(img.size() < raw.size() / 2 + 200 * 1024);
    CHECK(img.find("<string>whole disk (Apple_HFSX : 0)</string>") != std::string::npos);
    CHECK(dmg::writeUdzo((dir / "raw.img").u8string(), (dir / "y.dmg").u8string(), d));
    CHECK(readBytes(dir / "y.dmg") == img);
    // Not a whole number of sectors.
    writeBytes(dir / "odd.img", "odd");
    Diagnostics bad;
    CHECK(!dmg::writeUdzo((dir / "odd.img").u8string(), (dir / "z.dmg").u8string(), bad));
    CHECK(hasCode(bad, "KOMPOU4105"));
    // The volume of dmg_hfs_volume as a disk image.
    auto vol = scratchRoot() / "hfs" / "volume.img";
    if (std::filesystem::exists(vol)) {
        CHECK(dmg::writeUdzo(vol.u8string(), (dir / "volume.dmg").u8string(), d));
        CHECK(readUdzo(readBytes(dir / "volume.dmg"), &why) == readBytes(vol));
    }
}

// A reader of binary property lists with one dictionary (what dmg::binaryPlist writes): each value as
// text ("true", "7", "1.5", the string, or "data:<size>").
std::map<std::string, std::string> readPlist(const std::string& b) {
    std::map<std::string, std::string> out;
    if (b.size() < 40 || b.compare(0, 8, "bplist00") != 0) return out;
    size_t t = b.size() - 32;
    int offsetSize = uint8_t(b[t + 6]), refSize = uint8_t(b[t + 7]);
    uint64_t count = be64At(b, t + 8), top = be64At(b, t + 16), table = be64At(b, t + 24);
    auto uint = [&](size_t o, int n) {
        uint64_t v = 0;
        for (int k = 0; k < n; ++k) v = v << 8 | uint8_t(b[o + k]);
        return v;
    };
    auto offset = [&](uint64_t ref) { return size_t(uint(size_t(table + ref * offsetSize), offsetSize)); };
    auto length = [&](size_t& o) {  // the count of an object at o; o moves to its contents
        size_t n = uint8_t(b[o]) & 0x0F;
        ++o;
        if (n == 15) {
            int size = 1 << (uint8_t(b[o]) & 0x0F);
            n = size_t(uint(o + 1, size));
            o += 1 + size;
        }
        return n;
    };
    auto text = [&](uint64_t ref) -> std::string {
        size_t o = offset(ref);
        uint8_t m = uint8_t(b[o]);
        if (m == 0x08) return "false";
        if (m == 0x09) return "true";
        if ((m & 0xF0) == 0x10) return std::to_string(int64_t(uint(o + 1, 1 << (m & 0x0F))));
        if (m == 0x23) {
            uint64_t bits = uint(o + 1, 8);
            double r;
            std::memcpy(&r, &bits, 8);
            char buf[32];
            std::snprintf(buf, sizeof buf, "%g", r);
            return buf;
        }
        size_t n = length(o);
        if ((m & 0xF0) == 0x40) return "data:" + std::to_string(n);
        if ((m & 0xF0) == 0x50) return b.substr(o, n);
        if ((m & 0xF0) == 0x60) {
            std::string s;
            for (size_t k = 0; k < n; ++k) {
                uint16_t c = uint16_t(uint(o + 2 * k, 2));
                s += c < 0x80 ? std::string(1, char(c)) : "U+" + std::to_string(c);
            }
            return s;
        }
        return "?";
    };
    if (top >= count) return out;
    size_t o = offset(top);
    if ((uint8_t(b[o]) & 0xF0) != 0xD0) return out;
    size_t n = length(o);
    for (size_t k = 0; k < n; ++k)
        out[text(uint(o + k * refSize, refSize))] = text(uint(o + (n + k) * refSize, refSize));
    return out;
}

struct DsRecord {
    std::u16string name;
    std::string code, type, data;
};

// A reader of a .DS_Store: the Bud1 header, the info block, the DSDB block and its one leaf node.
std::vector<DsRecord> readDsStore(const std::string& f, std::string* why) {
    auto fail = [&](const char* m) {
        *why = m;
        return std::vector<DsRecord>{};
    };
    if (f.size() < 36 || be32At(f, 0) != 1 || f.compare(4, 4, "Bud1") != 0) return fail("no Bud1 header");
    std::string b = f.substr(4);
    uint32_t infoOffset = be32At(b, 4), infoSize = be32At(b, 8);
    if (be32At(b, 12) != infoOffset || infoOffset + infoSize > b.size()) return fail("bad info block");
    uint32_t blocks = be32At(b, infoOffset);
    std::vector<uint32_t> address(blocks);
    for (uint32_t k = 0; k < blocks; ++k) address[k] = be32At(b, infoOffset + 8 + 4 * k);
    size_t o = infoOffset + 8 + 4 * ((blocks + 255) / 256 * 256);
    if (be32At(b, o) != 1 || b[o + 4] != 4 || b.compare(o + 5, 4, "DSDB") != 0) return fail("no DSDB entry");
    uint32_t dsdb = be32At(b, o + 9);
    // The free lists: each free block is aligned to its size and overlaps no block in use.
    o += 13;
    for (int k = 0; k < 32; ++k) {
        uint32_t n = be32At(b, o);
        o += 4;
        for (uint32_t i = 0; i < n; ++i, o += 4) {
            uint32_t at = be32At(b, o);
            if (at % (1u << k)) return fail("free block not aligned");
            for (auto a : address) {
                uint32_t start = a & ~31u, end = start + (1u << (a & 31));
                if (at < end && start < at + (1u << k)) return fail("free block in use");
            }
        }
    }
    auto block = [&](uint32_t id) { return address[id] & ~31u; };
    if (dsdb >= blocks) return fail("bad DSDB block");
    size_t d = block(dsdb);
    uint32_t root = be32At(b, d), levels = be32At(b, d + 4), count = be32At(b, d + 8);
    if (levels != 0 || be32At(b, d + 12) != 1 || be32At(b, d + 16) != 4096) return fail("bad DSDB");
    size_t n = block(root);
    if (be32At(b, n) != 0 || be32At(b, n + 4) != count) return fail("bad leaf");
    std::vector<DsRecord> records;
    n += 8;
    for (uint32_t k = 0; k < count; ++k) {
        DsRecord r;
        uint32_t len = be32At(b, n);
        for (uint32_t i = 0; i < len; ++i) r.name += char16_t(be16At(b, n + 4 + 2 * i));
        n += 4 + 2 * len;
        r.code = b.substr(n, 4);
        r.type = b.substr(n + 4, 4);
        n += 8;
        size_t size = r.type == "blob" ? be32At(b, n) : r.type == "long" || r.type == "type" ? 0 : 999999;
        if (size == 999999) return fail("unknown data type");
        if (r.type == "blob") n += 4;
        else size = 4;
        r.data = b.substr(n, size);
        n += size;
        records.push_back(r);
    }
    return records;
}

TEST(dmg_ds_store) {
    std::string why;
    // Property lists: values, a long string, and a string that is not ASCII.
    std::string longText(40, 'w');
    std::vector<std::pair<std::string, dmg::PlistValue>> dict(5);
    dict[0] = {"zeta", {dmg::PlistValue::Type::Bool, true}};
    dict[1] = {"alpha", {dmg::PlistValue::Type::Int, false, 300}};
    dict[2] = {"mid", {dmg::PlistValue::Type::Real, false, 0, 1.5}};
    dict[3] = {"text", {dmg::PlistValue::Type::String, false, 0, 0, longText}};
    dict[4] = {"uni", {dmg::PlistValue::Type::String, false, 0, 0, "\xC3\xA9"}};
    auto plist = readPlist(dmg::binaryPlist(dict));
    CHECK_EQ(plist.size(), size_t(5));
    CHECK_EQ(plist["zeta"], std::string("true"));
    CHECK_EQ(plist["alpha"], std::string("300"));
    CHECK_EQ(plist["mid"], std::string("1.5"));
    CHECK_EQ(plist["text"], longText);
    CHECK_EQ(plist["uni"], std::string("U+233"));

    // The alias of the background picture.
    dmg::AliasTarget target;
    target.volumeName = "Unit Synth";
    target.volumeCreated = 0x12345678;
    target.path = ".background/back.png";
    target.fileId = 18;
    target.parentId = 17;
    target.created = 0x12345678;
    std::string alias = dmg::aliasRecord(target);
    CHECK_EQ(be16At(alias, 4), uint16_t(alias.size()));
    CHECK_EQ(be16At(alias, 6), uint16_t(2));
    CHECK_EQ(alias.substr(10, 11), std::string("\x0AUnit Synth"));
    CHECK_EQ(alias.substr(42, 2), std::string("H+"));
    CHECK_EQ(be32At(alias, 46), 17u);
    CHECK_EQ(alias.substr(50, 9), std::string("\x08" "back.png"));
    CHECK_EQ(be32At(alias, 114), 18u);
    std::map<int, std::string> tags;
    for (size_t o = 150; o + 4 <= alias.size();) {
        int type = int16_t(be16At(alias, o));
        uint16_t len = be16At(alias, o + 2);
        if (type == -1) break;
        tags[type] = alias.substr(o + 4, len);
        o += 4 + len + len % 2;
    }
    CHECK_EQ(tags[0], std::string(".background"));
    CHECK_EQ(be32At(tags[1], 0), 17u);
    CHECK_EQ(tags[2], std::string("Unit Synth:.background:back.png"));
    CHECK_EQ(tags[18], std::string("/.background/back.png"));
    CHECK_EQ(tags[19], std::string("/Volumes/Unit Synth"));
    CHECK_EQ(be16At(tags[14], 0), uint16_t(8));
    CHECK(alias.compare(alias.size() - 4, 4, std::string("\xFF\xFF\0\0", 4)) == 0);

    // The .DS_Store: the window, the icon view with the picture, and the icons sorted without case.
    dmg::FinderWindow w;
    w.width = 600;
    w.height = 380;
    w.icons = {{"Unit Synth.pkg", 300, 190}, {"Applications", 450, 190}, {"\xC3\xA9t\xC3\xA9", 10, 20}};
    w.backgroundAlias = alias;
    std::string store = dmg::dsStore(w);
    auto records = readDsStore(store, &why);
    if (!why.empty()) std::fprintf(stderr, "  readDsStore: %s\n", why.c_str());
    CHECK_EQ(records.size(), size_t(7));
    std::vector<std::string> order;
    for (auto& r : records) order.push_back(std::string(1, char(r.name[0])) + r.code);
    std::vector<std::string> expected = {".bwsp", ".icvl", ".icvp", ".vSrn", "AIloc", "eIloc", "UIloc"};
    CHECK(order == expected);
    CHECK_EQ(records[5].name, std::u16string(u"e\u0301te\u0301"));
    CHECK_EQ(records[6].data, std::string("\0\0\x01\x2C\0\0\0\xBE\xFF\xFF\xFF\xFF\xFF\xFF\0\0", 16));
    auto bwsp = readPlist(records[0].data);
    CHECK_EQ(bwsp["WindowBounds"], std::string("{{200, 120}, {600, 380}}"));
    CHECK_EQ(bwsp["ShowToolbar"], std::string("false"));
    auto icvp = readPlist(records[2].data);
    CHECK_EQ(icvp["backgroundType"], std::string("2"));
    CHECK_EQ(icvp["backgroundImageAlias"], "data:" + std::to_string(alias.size()));
    CHECK_EQ(icvp["iconSize"], std::string("128"));
    CHECK_EQ(icvp["arrangeBy"], std::string("none"));
    CHECK_EQ(records[1].type + records[1].data, std::string("typeicnv"));
    // Without a picture.
    w.backgroundAlias.clear();
    records = readDsStore(dmg::dsStore(w), &why);
    CHECK_EQ(readPlist(records[2].data)["backgroundType"], std::string("0"));
    CHECK_EQ(readPlist(records[2].data).count("backgroundImageAlias"), size_t(0));

    // PNG size.
    std::string png = std::string("\x89PNG\r\n\x1a\n\0\0\0\x0DIHDR", 16) + std::string("\0\0\x02\x80\0\0\x01\x90", 8);
    CHECK(dmg::pngSize(png) == std::make_pair(640, 400));
    CHECK(dmg::pngSize("GIF89a") == std::make_pair(0, 0));
}
#endif

} // namespace

int main() {
    for (auto& t : registry()) {
        int before = g_failures;
        t.fn();
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", t.name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    std::error_code ec;
    if (g_failures == 0) std::filesystem::remove_all(scratchRoot(), ec);
    return g_failures == 0 ? 0 : 1;
}
