// Tests of the PE resources of the Win32 compatibility layer (winapi/src/Pe.cpp, Resources.cpp):
// LoadLibraryExW + FindResourceW, BeginUpdateResourceW / UpdateResourceW / EndUpdateResourceW and the
// version information, on small DLLs this test assembles (MSVC's layout: .text, .rsrc, .reloc). Whether the results
// agree with Windows is checked by the Windows job (porting/common/tests/windows/pe_compare.cpp) on DLLs MSVC links.
//
//   kompou_pe_tests <work dir> [<versioned DLL to write>]
//
// With a second argument, the test also writes a DLL with a version resource there (the root's unit test
// versioned_and_unversioned_files reads it when no CA host DLL is embedded).
#include <windows.h>

#include "../winapi/src/Pe.h"

#include <cstdio>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;

namespace {

int g_checks = 0;
int g_failures = 0;

#define CHECK(cond)                                                                       \
    do {                                                                                  \
        ++g_checks;                                                                       \
        if (!(cond)) {                                                                    \
            ++g_failures;                                                                 \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                 \
    } while (0)

void put16(std::string& s, size_t o, uint16_t v) {
    s[o] = char(v & 0xFF);
    s[o + 1] = char(v >> 8);
}
void put32(std::string& s, size_t o, uint32_t v) {
    for (int i = 0; i < 4; ++i) s[o + size_t(i)] = char((v >> (8 * i)) & 0xFF);
}
uint32_t get32(const std::string& s, size_t o) {
    uint32_t v = 0;
    for (int i = 3; i >= 0; --i) v = v << 8 | uint8_t(s[o + size_t(i)]);
    return v;
}

struct Layout {
    bool plus = true;           // PE32+ (x64) or PE32 (x86)
    bool reloc = true;          // a .reloc section after .rsrc
    bool otherAfter = false;    // a .data section after .rsrc instead
    bool certificate = false;   // a certificate table entry
    bool overlay = false;       // bytes after the last section
    uint32_t checksum = 0;
};

constexpr uint32_t kFileAlign = 0x200, kSectionAlign = 0x1000;

/// A DLL as MSVC lays one out: headers, .text, .rsrc (an empty resource directory), .reloc (one block).
std::string makeDll(const Layout& l) {
    const uint16_t optSize = l.plus ? 240 : 224;
    const int sections = 2 + (l.reloc || l.otherAfter ? 1 : 0);
    std::string s(0x400, '\0');  // SizeOfHeaders
    s[0] = 'M';
    s[1] = 'Z';
    put32(s, 0x3C, 0x80);
    std::memcpy(&s[0x80], "PE\0\0", 4);
    size_t coff = 0x84;
    put16(s, coff, l.plus ? 0x8664 : 0x14C);
    put16(s, coff + 2, uint16_t(sections));
    put16(s, coff + 16, optSize);
    put16(s, coff + 18, 0x2022);  // EXECUTABLE_IMAGE | LARGE_ADDRESS_AWARE | DLL
    size_t opt = coff + 20;
    put16(s, opt, l.plus ? 0x20B : 0x10B);
    put32(s, opt + 32, kSectionAlign);
    put32(s, opt + 36, kFileAlign);
    put16(s, opt + 40, 6);  // MajorOperatingSystemVersion
    put16(s, opt + 48, 6);  // MajorSubsystemVersion
    put32(s, opt + 60, 0x400);
    put32(s, opt + 64, l.checksum);
    put16(s, opt + 68, 2);  // IMAGE_SUBSYSTEM_WINDOWS_GUI
    size_t dirs = opt + (l.plus ? 108 : 92);
    put32(s, dirs, 16);
    dirs += 4;
    size_t table = opt + optSize;
    auto section = [&](int i, const char* name, uint32_t va, uint32_t vsize, uint32_t raw, uint32_t rawSize, uint32_t ch) {
        size_t o = table + size_t(i) * 40;
        std::memcpy(&s[o], name, std::strlen(name));
        put32(s, o + 8, vsize);
        put32(s, o + 12, va);
        put32(s, o + 16, rawSize);
        put32(s, o + 20, raw);
        put32(s, o + 36, ch);
    };
    // .text: one RET.
    section(0, ".text", 0x1000, 1, 0x400, 0x200, 0x60000020);
    s.resize(0x600, '\0');
    s[0x400] = char(0xC3);
    // .rsrc: an empty resource directory (16 bytes).
    section(1, ".rsrc", 0x2000, 16, 0x600, 0x200, 0x40000040);
    s.resize(0x800, '\0');
    put32(s, dirs + 2 * 8, 0x2000);
    put32(s, dirs + 2 * 8 + 4, 16);
    uint32_t sizeOfImage = 0x3000;
    uint32_t initialized = 0x200;
    if (l.reloc || l.otherAfter) {
        // .reloc: one block for page 0x1000 with an ABSOLUTE (padding) entry and a DIR64/HIGHLOW entry.
        section(2, l.otherAfter ? ".data" : ".reloc", 0x3000, 12, 0x800, 0x200,
                l.otherAfter ? 0xC0000040 : 0x42000040);
        s.resize(0xA00, '\0');
        put32(s, 0x800, 0x1000);
        put32(s, 0x804, 12);
        put16(s, 0x808, uint16_t((l.plus ? 0xA000 : 0x3000) | 0x010));
        put16(s, 0x80A, 0);
        if (!l.otherAfter) {
            put32(s, dirs + 5 * 8, 0x3000);
            put32(s, dirs + 5 * 8 + 4, 12);
        }
        sizeOfImage = 0x4000;
        initialized += 0x200;
    }
    put32(s, opt + 8, initialized);
    put32(s, opt + 56, sizeOfImage);
    if (l.certificate) {
        put32(s, dirs + 4 * 8, uint32_t(s.size()));
        put32(s, dirs + 4 * 8 + 4, 8);
        s.append(8, '\0');
    }
    if (l.overlay) s.append(16, 'x');
    return s;
}

/// A VS_VERSIONINFO block (as rc.exe writes one): the fixed info, a StringFileInfo and VarFileInfo\Translation.
std::string makeVersionInfo(uint16_t a, uint16_t b, uint16_t c, uint16_t d, uint16_t lang) {
    auto pad4 = [](std::string& x) { x.resize((x.size() + 3) & ~size_t(3), '\0'); };
    auto u16 = [](const std::u16string& k) {
        std::string x;
        for (char16_t ch : k) x += char(ch & 0xFF), x += char(ch >> 8);
        x += std::string(2, '\0');
        return x;
    };
    auto block = [&](const std::u16string& key, uint16_t type, const std::string& value, uint16_t valueLength,
                     const std::string& children) {
        std::string x(6, '\0');
        x += u16(key);
        pad4(x);
        x += value;
        pad4(x);
        x += children;
        put16(x, 0, uint16_t(x.size()));
        put16(x, 2, valueLength);
        put16(x, 4, type);
        return x;
    };
    std::string fixed(52, '\0');
    put32(fixed, 0, 0xFEEF04BD);
    put32(fixed, 4, 0x00010000);
    put32(fixed, 8, uint32_t(a) << 16 | b);
    put32(fixed, 12, uint32_t(c) << 16 | d);
    put32(fixed, 16, uint32_t(a) << 16 | b);
    put32(fixed, 20, uint32_t(c) << 16 | d);
    put32(fixed, 32, 0x00040004);  // VOS_NT_WINDOWS32
    put32(fixed, 36, 2);           // VFT_DLL
    std::string desc = u16(u"Test DLL");
    std::string str = block(u"FileDescription", 1, desc, uint16_t(desc.size() / 2), "");
    std::string table = block(u"040904b0", 1, "", 0, str);
    std::string sfi = block(u"StringFileInfo", 1, "", 0, table);
    std::string tr(4, '\0');
    put16(tr, 0, lang);
    put16(tr, 2, 1200);
    std::string var = block(u"Translation", 0, tr, 4, "");
    std::string vfi = block(u"VarFileInfo", 1, "", 0, var);
    std::string children = sfi;
    pad4(children);
    children += vfi;
    return block(u"VS_VERSION_INFO", 0, fixed, 52, children);
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& p, const std::string& data) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << data;
}

std::wstring wide(const fs::path& p) {
    std::string u = p.string();
    return std::wstring(u.begin(), u.end());
}

/// Adds the version resource and two RCDATA resources through the Win32 API (as BuildPipeline.cpp does).
bool addResources(const fs::path& dll, const std::string& version) {
    HANDLE h = BeginUpdateResourceW(wide(dll).c_str(), FALSE);
    if (!h) return false;
    std::string protocol = "4";
    std::string scripts = "{\"a\":\"code\"}";
    bool ok = UpdateResourceW(h, MAKEINTRESOURCEW(16), MAKEINTRESOURCEW(1), 0x409, const_cast<char*>(version.data()),
                              DWORD(version.size())) &&
              UpdateResourceW(h, RT_RCDATA, L"KOMPOU_CAHOST_PROTOCOL", 0x409, protocol.data(), DWORD(protocol.size())) &&
              UpdateResourceW(h, RT_RCDATA, L"KOMPOU_DEFERRED_SCRIPTS", MAKELANGID(LANG_NEUTRAL, SUBLANG_NEUTRAL),
                              scripts.data(), DWORD(scripts.size()));
    if (!ok) {
        EndUpdateResourceW(h, TRUE);
        return false;
    }
    return EndUpdateResourceW(h, FALSE) != FALSE;
}

std::string resource(const fs::path& dll, LPCWSTR name, LPCWSTR type = RT_RCDATA) {
    HMODULE m = LoadLibraryExW(wide(dll).c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) return "<no module>";
    std::string out = "<not found>";
    if (HRSRC r = FindResourceW(m, name, type)) {
        HGLOBAL g = LoadResource(m, r);
        out.assign(static_cast<const char*>(LockResource(g)), SizeofResource(m, r));
    }
    FreeLibrary(m);
    return out;
}

void testWriteAndRead(const fs::path& work) {
    for (bool plus : {true, false}) {
        for (bool reloc : {true, false}) {
            Layout l;
            l.plus = plus;
            l.reloc = reloc;
            l.checksum = reloc ? 1 : 0;  // set: EndUpdateResourceW recomputes it
            auto dll = work / (std::string("dll-") + (plus ? "64" : "32") + (reloc ? "-reloc" : "") + ".dll");
            std::string before = makeDll(l);
            writeFile(dll, before);
            auto version = makeVersionInfo(1, 2, 3, 4, 0x409);
            CHECK(addResources(dll, version));
            std::string after = readFile(dll);

            // The resources, through the API and through Pe.cpp.
            CHECK(resource(dll, L"KOMPOU_CAHOST_PROTOCOL") == "4");
            CHECK(resource(dll, L"kompou_cahost_protocol") == "4");  // names without regard to case
            CHECK(resource(dll, L"KOMPOU_DEFERRED_SCRIPTS") == "{\"a\":\"code\"}");
            CHECK(resource(dll, L"#1", MAKEINTRESOURCEW(16)) == version);
            CHECK(resource(dll, L"MISSING") == "<not found>");
            CHECK(GetLastError() == ERROR_RESOURCE_NAME_NOT_FOUND);
            std::vector<winapi::pe::Resource> res;
            std::string error;
            CHECK(winapi::pe::readResources(after, res, error));
            CHECK(res.size() == 3);
            // The loader's order: types by ID (RT_RCDATA 10 before RT_VERSION 16), names before IDs, names sorted.
            if (res.size() == 3) {
                CHECK(res[0].type.isId && res[0].type.id == 10 && res[0].name.name == u"KOMPOU_CAHOST_PROTOCOL");
                CHECK(res[1].type.id == 10 && res[1].name.name == u"KOMPOU_DEFERRED_SCRIPTS" && res[1].language == 0);
                CHECK(res[2].type.id == 16 && res[2].name.isId && res[2].name.id == 1 && res[2].language == 0x409);
            }
            // Names written in upper case, as UpdateResourceW writes them (the loader would not find "kompou_lower").
            {
                std::string image = after;
                auto more = res;
                winapi::pe::Resource lower;
                lower.type = winapi::pe::ResourceId::fromName(u"kompou_type");
                lower.name = winapi::pe::ResourceId::fromName(u"kompou_lower");
                lower.data = "lower";
                more.push_back(lower);
                std::vector<winapi::pe::Resource> back;
                CHECK(winapi::pe::writeResources(image, more, error) && winapi::pe::readResources(image, back, error));
                CHECK(back.size() == 4 && !back[0].type.isId && back[0].type.name == u"KOMPOU_TYPE" &&
                      back[0].name.name == u"KOMPOU_LOWER" && back[0].data == "lower");
            }

            // The headers: the resource section grew; .reloc moved after it with its content; SizeOfImage follows.
            size_t opt = 0x84 + 20;
            size_t dirs = opt + (plus ? 112 : 96);
            size_t table = opt + (plus ? 240 : 224);
            uint32_t rsrcVsize = get32(after, table + 40 + 8), rsrcRaw = get32(after, table + 40 + 16);
            CHECK(get32(after, dirs + 2 * 8) == 0x2000);
            CHECK(get32(after, dirs + 2 * 8 + 4) == rsrcVsize);
            CHECK(rsrcRaw % kFileAlign == 0 && rsrcRaw >= rsrcVsize);
            if (reloc) {
                uint32_t relocVa = get32(after, table + 80 + 12), relocRaw = get32(after, table + 80 + 20);
                CHECK(relocVa == ((0x2000 + rsrcVsize + kSectionAlign - 1) & ~(kSectionAlign - 1)));
                CHECK(relocRaw == 0x600 + rsrcRaw);
                CHECK(get32(after, dirs + 5 * 8) == relocVa);
                CHECK(after.compare(relocRaw, 12, before, 0x800, 12) == 0);
                CHECK(get32(after, opt + 56) == relocVa + kSectionAlign);
                CHECK(after.size() == size_t(relocRaw) + 0x200);
                CHECK(get32(after, opt + 64) == winapi::pe::checksum(after));
            } else {
                CHECK(get32(after, opt + 56) == ((0x2000 + rsrcVsize + kSectionAlign - 1) & ~(kSectionAlign - 1)));
                CHECK(get32(after, opt + 64) == 0);  // not set before: left at 0
            }
            CHECK(get32(after, opt + 8) == (reloc ? 0x200u : 0u) + rsrcRaw);  // SizeOfInitializedData
            CHECK(after.compare(0x400, 0x200, before, 0x400, 0x200) == 0);  // .text unchanged

            // Replacing and deleting: the same name and language replace; no data deletes.
            HANDLE h = BeginUpdateResourceW(wide(dll).c_str(), FALSE);
            CHECK(h != nullptr);
            std::string bigger(70000, 'z');
            CHECK(UpdateResourceW(h, RT_RCDATA, L"KOMPOU_DEFERRED_SCRIPTS", 0, bigger.data(), DWORD(bigger.size())));
            CHECK(UpdateResourceW(h, RT_RCDATA, L"KOMPOU_CAHOST_PROTOCOL", 0x409, nullptr, 0));
            CHECK(EndUpdateResourceW(h, FALSE));
            CHECK(resource(dll, L"KOMPOU_DEFERRED_SCRIPTS") == bigger);
            CHECK(resource(dll, L"KOMPOU_CAHOST_PROTOCOL") == "<not found>");
            CHECK(resource(dll, L"#1", MAKEINTRESOURCEW(16)) == version);

            // Discarding leaves the file as it was.
            std::string kept = readFile(dll);
            h = BeginUpdateResourceW(wide(dll).c_str(), TRUE);
            CHECK(EndUpdateResourceW(h, TRUE));
            CHECK(readFile(dll) == kept);
        }
    }
}

void testVersionInfo(const fs::path& work) {
    auto dll = work / "versioned.dll";
    writeFile(dll, makeDll(Layout{}));
    CHECK(addResources(dll, makeVersionInfo(10, 20, 30, 40, 0x411)));
    DWORD handle = 7;
    DWORD size = GetFileVersionInfoSizeW(wide(dll).c_str(), &handle);
    CHECK(size > 0 && handle == 0);
    std::vector<char> buf(size);
    CHECK(GetFileVersionInfoW(wide(dll).c_str(), 0, size, buf.data()));
    VS_FIXEDFILEINFO* ffi = nullptr;
    UINT len = 0;
    CHECK(VerQueryValueW(buf.data(), L"\\", reinterpret_cast<void**>(&ffi), &len));
    CHECK(ffi && len == sizeof(VS_FIXEDFILEINFO));
    if (ffi) {
        CHECK(ffi->dwSignature == 0xFEEF04BD);
        CHECK(ffi->dwFileVersionMS == (10u << 16 | 20) && ffi->dwFileVersionLS == (30u << 16 | 40));
    }
    WORD* tr = nullptr;
    CHECK(VerQueryValueW(buf.data(), L"\\VarFileInfo\\Translation", reinterpret_cast<void**>(&tr), &len));
    CHECK(tr && len == 4 && tr[0] == 0x411 && tr[1] == 1200);
    CHECK(VerQueryValueW(buf.data(), L"\\varfileinfo\\translation", reinterpret_cast<void**>(&tr), &len));
    CHECK(!VerQueryValueW(buf.data(), L"\\VarFileInfo\\Missing", reinterpret_cast<void**>(&tr), &len));
    // String values are UTF-16 where wchar_t is 32 bits here: outside the range (the root does not read them).
    void* text = nullptr;
    CHECK(!VerQueryValueW(buf.data(), L"\\StringFileInfo\\040904b0\\FileDescription", &text, &len));

    // Files without version information.
    auto txt = work / "plain.txt";
    writeFile(txt, "hello\n");
    CHECK(GetFileVersionInfoSizeW(wide(txt).c_str(), &handle) == 0);
    CHECK(GetLastError() == ERROR_RESOURCE_DATA_NOT_FOUND);
    auto bare = work / "bare.dll";
    writeFile(bare, makeDll(Layout{}));
    CHECK(GetFileVersionInfoSizeW(wide(bare).c_str(), &handle) == 0);
    CHECK(GetLastError() == ERROR_RESOURCE_TYPE_NOT_FOUND);
    // A resource whose wLength (its first two bytes) says that it is longer than it is, or that is too short to have one:
    // VerQueryValueW would read past its end.
    for (std::string block : {std::string("\xFF\xFF\x34\x00\x00\x00V", 7), std::string("\x04\x00\x00\x00\x00\x00", 6), std::string("\x02", 1)}) {
        auto bad = work / "bad-version.dll";
        writeFile(bad, makeDll(Layout{}));
        HANDLE h = BeginUpdateResourceW(wide(bad).c_str(), FALSE);
        CHECK(UpdateResourceW(h, MAKEINTRESOURCEW(16), MAKEINTRESOURCEW(1), 0, block.data(), DWORD(block.size())));
        CHECK(EndUpdateResourceW(h, FALSE));
        CHECK(GetFileVersionInfoSizeW(wide(bad).c_str(), &handle) == 0);
        CHECK(GetLastError() == ERROR_RESOURCE_DATA_NOT_FOUND);
        CHECK(!GetFileVersionInfoW(wide(bad).c_str(), 0, size, buf.data()));
    }
    // A resource tree whose entries all lead to the same directory: `n` in each level give n * n * n resources, all with
    // the same data. A file of a few KB would take gigabytes.
    for (auto [n, bytes, good] : {std::tuple{2u, 16u, true}, std::tuple{30u, 4096u, false}, std::tuple{100u, 0u, false}}) {
        auto shared = work / "shared-resources.dll";
        std::string b = makeDll(Layout{});
        const size_t section = b.find(".rsrc");
        CHECK(section != std::string::npos);
        auto put = [](std::string& s, size_t at, uint32_t v) {
            for (int i = 0; i < 4; ++i) s[at + size_t(i)] = char(v >> (8 * i));
        };
        uint32_t rva = 0;
        for (int i = 3; i >= 0; --i) rva = rva << 8 | uint8_t(b[section + 12 + size_t(i)]);
        const uint32_t dir = 16 + 8 * n, data = 3 * dir + 16;
        std::string r(data + bytes, '\0');
        for (uint32_t level = 0; level < 3; ++level) {
            r[level * dir + 14] = char(n);
            for (uint32_t i = 0; i < n; ++i) {
                put(r, level * dir + 16 + 8 * i, i + 15);  // the types 15, 16 (a version), ...
                put(r, level * dir + 20 + 8 * i, level < 2 ? 0x80000000u + (level + 1) * dir : 3 * dir);
            }
        }
        put(r, 3 * dir, rva + data);
        put(r, 3 * dir + 4, bytes);
        for (size_t at : {section + 8, section + 16}) put(b, at, uint32_t(r.size()));
        put(b, section + 20, uint32_t(b.size()));
        writeFile(shared, b + r);
        HMODULE module = LoadLibraryExW(wide(shared).c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
        CHECK((module && FindResourceW(module, MAKEINTRESOURCEW(15), MAKEINTRESOURCEW(16))) == good);
        if (module) FreeLibrary(module);
    }
    CHECK(!GetFileVersionInfoW(wide(dll).c_str(), 0, 16, buf.data()));  // a buffer that is too small
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    CHECK(GetFileVersionInfoSizeW(wide(work / "missing.dll").c_str(), &handle) == 0);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
}

void testOutOfRange(const fs::path& work) {
    // Layouts EndUpdateResourceW does not rewrite: the file stays as it was.
    Layout signedDll, other, overlay;
    signedDll.certificate = true;
    other.reloc = false;
    other.otherAfter = true;
    overlay.overlay = true;
    for (auto* l : {&signedDll, &other, &overlay}) {
        auto dll = work / "out-of-range.dll";
        std::string before = makeDll(*l);
        writeFile(dll, before);
        HANDLE h = BeginUpdateResourceW(wide(dll).c_str(), FALSE);
        CHECK(h != nullptr);
        std::string data = "x";
        CHECK(UpdateResourceW(h, RT_RCDATA, L"X", 0, data.data(), 1));
        CHECK(!EndUpdateResourceW(h, FALSE));
        CHECK(GetLastError() == ERROR_NOT_SUPPORTED);
        CHECK(readFile(dll) == before);
    }
    // LoadLibraryExW loads resources only.
    auto dll = work / "flags.dll";
    writeFile(dll, makeDll(Layout{}));
    CHECK(LoadLibraryExW(wide(dll).c_str(), nullptr, 0) == nullptr);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(LoadLibraryExW(wide(work / "plain.txt").c_str(), nullptr,
                         LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE) == nullptr);
    CHECK(GetLastError() == ERROR_BAD_EXE_FORMAT);
    CHECK(BeginUpdateResourceW(wide(work / "plain.txt").c_str(), FALSE) == nullptr);
}

void testOwnModule() {
    // The module's own resources: the CA hosts the build embedded (none, or KOMPOU_CAHOST_<ARCH>).
    HRSRC r = FindResourceW(nullptr, L"KOMPOU_CAHOST_X64", RT_RCDATA);
#if defined(KOMPOU_TEST_CAHOST_X64)
    CHECK(r != nullptr);
    if (r) {
        std::string data(static_cast<const char*>(LockResource(LoadResource(nullptr, r))), SizeofResource(nullptr, r));
        CHECK(data == readFile(KOMPOU_TEST_CAHOST_X64));
        CHECK(winapi::pe::isPe(data));
    }
#else
    CHECK(r == nullptr);
#endif
    CHECK(FindResourceW(nullptr, L"KOMPOU_CAHOST_NONE", RT_RCDATA) == nullptr);
}

void testVersionedFile(const fs::path& out) {
    writeFile(out, makeDll(Layout{}));
    CHECK(addResources(out, makeVersionInfo(1, 0, 0, 0, 0x409)));
}

} // namespace

int main(int argc, char** argv) {
    if (argc < 2 || argc > 3) {
        std::fprintf(stderr, "usage: kompou_pe_tests <work dir> [<versioned DLL to write>]\n");
        return 2;
    }
    fs::path work = fs::absolute(argv[1]);
    std::error_code ec;
    fs::remove_all(work, ec);
    fs::create_directories(work);
    testWriteAndRead(work);
    testVersionInfo(work);
    testOutOfRange(work);
    testOwnModule();
    if (argc == 3) testVersionedFile(argv[2]);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
