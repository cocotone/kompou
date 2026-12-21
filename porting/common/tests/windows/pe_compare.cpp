// The PE part of the Win32 compatibility layer (porting/common/winapi/src/Pe.cpp) against Windows.
// Windows only: the porting-windows job of test.yml (level full)
// builds it with MSVC and runs it on the x64 CA host DLL of cahosts.yml and on DLLs of the system.
//
//   pe_compare <work dir> <CA host DLL> [<more DLLs to read>...]
//
// 1. Reading: for each DLL, the resources Pe.cpp reads equal those LoadLibraryExW + EnumResource*ExW + FindResourceExW
//    give (type, name, language, data); VS_FIXEDFILEINFO and VarFileInfo\Translation from Pe.cpp's versionValue
//    equal VerQueryValueW's; pe::checksum equals MapFileAndCheckSumW's. Pe.cpp reads the file alone, so Windows is
//    kept to it too: the DLL is copied to the work dir under another name first (away from its en-US\<name>.mui, and
//    from the side-by-side redirection of comctl32.dll, which loaded another build), resources are enumerated with
//    RESOURCE_ENUM_LN and the version is read with FILE_VER_GET_NEUTRAL. Otherwise Windows adds the resources of the
//    system DLLs' .mui files (shell32.dll's UIFILE, XML, ...) and their version.
// 2. Writing: the CA host with resources added by UpdateResourceW and the same one written by Pe.cpp's
//    writeResources have the same resources; Windows maps the Pe.cpp one as an image (LoadLibraryExW with
//    DONT_RESOLVE_DLL_REFERENCES) and updates it again; the header fields of both are printed.
// 3. The last errors the porting tests expect: GetFileVersionInfoSizeW on a text file and on a DLL without a version
//    resource.
#include "../../winapi/src/Pe.h"

#include <windows.h>
#include <imagehlp.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <tuple>
#include <vector>

namespace fs = std::filesystem;
namespace pe = winapi::pe;

namespace {

int g_failures = 0;

void fail(const std::string& what) {
    ++g_failures;
    std::printf("FAIL %s\n", what.c_str());
}

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(f), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& p, const std::string& data) {
    std::ofstream f(p, std::ios::binary | std::ios::trunc);
    f << data;
}

std::string idText(const pe::ResourceId& id) {
    if (id.isId) return "#" + std::to_string(id.id);
    std::string s;
    for (char16_t c : id.name) s += c < 0x80 ? char(c) : '?';
    return s;
}

using Key = std::tuple<std::string, std::string, uint16_t>;  // type, name, language

std::map<Key, std::string> keyed(const std::vector<pe::Resource>& rs) {
    std::map<Key, std::string> m;
    for (auto& r : rs) m[{idText(r.type), idText(r.name), r.language}] = r.data;
    return m;
}

pe::ResourceId fromWin(LPCWSTR p) {
    if (IS_INTRESOURCE(p)) return pe::ResourceId::fromId(uint16_t(reinterpret_cast<ULONG_PTR>(p)));
    return pe::ResourceId::fromName(std::u16string(reinterpret_cast<const char16_t*>(p)));
}

struct EnumContext {
    std::vector<pe::Resource>* out;
};

BOOL CALLBACK onLanguage(HMODULE m, LPCWSTR type, LPCWSTR name, WORD lang, LONG_PTR p) {
    auto* c = reinterpret_cast<EnumContext*>(p);
    HRSRC r = FindResourceExW(m, type, name, lang);
    if (!r) return TRUE;
    pe::Resource res;
    res.type = fromWin(type);
    res.name = fromWin(name);
    res.language = lang;
    res.data.assign(static_cast<const char*>(LockResource(LoadResource(m, r))), SizeofResource(m, r));
    c->out->push_back(std::move(res));
    return TRUE;
}

BOOL CALLBACK onName(HMODULE m, LPCWSTR type, LPWSTR name, LONG_PTR p) {
    EnumResourceLanguagesExW(m, type, name, onLanguage, p, RESOURCE_ENUM_LN, 0);
    return TRUE;
}

BOOL CALLBACK onType(HMODULE m, LPWSTR type, LONG_PTR p) {
    EnumResourceNamesExW(m, type, onName, p, RESOURCE_ENUM_LN, 0);
    return TRUE;
}

/// The resources as Windows gives them.
bool windowsResources(const fs::path& dll, std::vector<pe::Resource>& out) {
    HMODULE m = LoadLibraryExW(dll.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE);
    if (!m) return false;
    EnumContext ctx{&out};
    EnumResourceTypesExW(m, onType, reinterpret_cast<LONG_PTR>(&ctx), RESOURCE_ENUM_LN, 0);
    FreeLibrary(m);
    return true;
}

bool sameResources(const std::string& what, const std::vector<pe::Resource>& a, const std::vector<pe::Resource>& b) {
    auto ka = keyed(a), kb = keyed(b);
    bool same = true;
    for (auto& [k, v] : ka) {
        auto it = kb.find(k);
        if (it == kb.end()) {
            fail(what + ": only in the first: " + std::get<0>(k) + "/" + std::get<1>(k) + "/" + std::to_string(std::get<2>(k)));
            same = false;
        } else if (it->second != v) {
            fail(what + ": data differs: " + std::get<0>(k) + "/" + std::get<1>(k));
            same = false;
        }
    }
    for (auto& [k, v] : kb)
        if (!ka.count(k)) {
            fail(what + ": only in the second: " + std::get<0>(k) + "/" + std::get<1>(k) + "/" + std::to_string(std::get<2>(k)));
            same = false;
        }
    return same;
}

void compareRead(const fs::path& work, const fs::path& original) {
    std::string name = original.filename().string();
    fs::create_directories(work / "read");
    fs::path dll = work / "read" / (original.stem().wstring() + L"-copy" + original.extension().wstring());
    fs::copy_file(original, dll, fs::copy_options::overwrite_existing);
    std::string image = readFile(dll);
    std::vector<pe::Resource> ours, theirs;
    std::string error;
    if (!pe::readResources(image, ours, error)) {
        fail(name + ": Pe.cpp: " + error);
        return;
    }
    if (!windowsResources(dll, theirs)) {
        fail(name + ": LoadLibraryExW failed");
        return;
    }
    bool same = sameResources(name + " (Pe.cpp, Windows)", ours, theirs);
    std::printf("%s %s: %zu resources\n", same ? "ok  " : "FAIL", name.c_str(), ours.size());

    // Version information.
    DWORD handle = 0, size = GetFileVersionInfoSizeExW(FILE_VER_GET_NEUTRAL, dll.c_str(), &handle);
    const pe::Resource* version = nullptr;
    for (auto& r : ours)
        if (r.type.isId && r.type.id == 16 && !version) version = &r;
    if (size && version) {
        std::vector<char> buf(size);
        GetFileVersionInfoExW(FILE_VER_GET_NEUTRAL, dll.c_str(), 0, size, buf.data());
        struct Query { const wchar_t* path; const char* shown; };
        for (const Query& query : {Query{L"\\", "\\"}, Query{L"\\VarFileInfo\\Translation", "\\VarFileInfo\\Translation"}}) {
            void* p = nullptr;
            UINT len = 0;
            bool winOk = VerQueryValueW(buf.data(), query.path, &p, &len) && p;
            size_t off = 0, olen = 0;
            bool text = false;
            std::u16string u(reinterpret_cast<const char16_t*>(query.path));
            bool ourOk = pe::versionValue(version->data, u, off, olen, text);
            if (winOk != ourOk || (winOk && (olen != len || version->data.compare(off, olen, static_cast<char*>(p), len) != 0)))
                fail(name + ": version value differs at " + query.shown);
        }
    } else if (bool(size) != bool(version)) {
        fail(name + ": GetFileVersionInfoSizeExW and Pe.cpp disagree on the version resource");
    }

    // The checksum.
    DWORD headerSum = 0, computed = 0;
    if (MapFileAndCheckSumW(dll.c_str(), &headerSum, &computed) != CHECKSUM_SUCCESS)
        fail(name + ": MapFileAndCheckSumW failed");
    else if (computed != pe::checksum(image))
        fail(name + ": checksum differs (Windows " + std::to_string(computed) + ", Pe.cpp " + std::to_string(pe::checksum(image)) + ")");
}

void printHeaders(const char* label, const std::string& image) {
    size_t peOff = *reinterpret_cast<const uint32_t*>(image.data() + 0x3C);
    auto* nt = reinterpret_cast<const IMAGE_NT_HEADERS*>(image.data() + peOff);
    auto* sec = IMAGE_FIRST_SECTION(nt);
    bool plus = nt->OptionalHeader.Magic == IMAGE_NT_OPTIONAL_HDR64_MAGIC;
    auto* opt64 = reinterpret_cast<const IMAGE_OPTIONAL_HEADER64*>(&nt->OptionalHeader);
    auto* opt32 = reinterpret_cast<const IMAGE_OPTIONAL_HEADER32*>(&nt->OptionalHeader);
    std::printf("  %s: size %zu, SizeOfImage 0x%lx, SizeOfInitializedData 0x%lx, CheckSum 0x%lx\n", label, image.size(),
                plus ? opt64->SizeOfImage : opt32->SizeOfImage,
                plus ? opt64->SizeOfInitializedData : opt32->SizeOfInitializedData,
                plus ? opt64->CheckSum : opt32->CheckSum);
    for (WORD i = 0; i < nt->FileHeader.NumberOfSections; ++i)
        std::printf("    %-8.8s va 0x%06lx vsize 0x%06lx raw 0x%06lx rawsize 0x%06lx\n",
                    reinterpret_cast<const char*>(sec[i].Name), sec[i].VirtualAddress, sec[i].Misc.VirtualSize,
                    sec[i].PointerToRawData, sec[i].SizeOfRawData);
}

void compareWrite(const fs::path& work, const fs::path& cahost) {
    std::string scripts(5000, 's'), native = "{\"entries\":{}}", lower = "lower-case name";
    auto windowsCopy = work / "cahost-windows.dll", oursCopy = work / "cahost-pecpp.dll";
    fs::copy_file(cahost, windowsCopy, fs::copy_options::overwrite_existing);
    HANDLE h = BeginUpdateResourceW(windowsCopy.c_str(), FALSE);
    bool ok = h && UpdateResourceW(h, RT_RCDATA, L"KOMPOU_DEFERRED_SCRIPTS", 0, scripts.data(), DWORD(scripts.size())) &&
              UpdateResourceW(h, RT_RCDATA, L"KOMPOU_NATIVE", 0, native.data(), DWORD(native.size())) &&
              UpdateResourceW(h, RT_RCDATA, L"kompou_lower", 0, lower.data(), DWORD(lower.size())) &&
              EndUpdateResourceW(h, FALSE);
    if (!ok) {
        fail("UpdateResourceW on the CA host failed: " + std::to_string(GetLastError()));
        return;
    }

    std::string image = readFile(cahost);
    std::vector<pe::Resource> rs;
    std::string error;
    pe::readResources(image, rs, error);
    auto add = [&](const char16_t* n, const std::string& data) {
        pe::Resource r;
        r.type = pe::ResourceId::fromId(10);
        r.name = pe::ResourceId::fromName(n);
        r.data = data;
        rs.push_back(r);
    };
    add(u"KOMPOU_DEFERRED_SCRIPTS", scripts);
    add(u"KOMPOU_NATIVE", native);
    add(u"kompou_lower", lower);
    if (!pe::writeResources(image, rs, error)) {
        fail("Pe.cpp writeResources on the CA host: " + error);
        return;
    }
    writeFile(oursCopy, image);

    std::vector<pe::Resource> fromWindows, fromOurs;
    windowsResources(windowsCopy, fromWindows);
    windowsResources(oursCopy, fromOurs);
    bool same = sameResources("written (UpdateResourceW, Pe.cpp)", fromWindows, fromOurs);
    std::printf("%s the CA host written by UpdateResourceW and by Pe.cpp: %zu / %zu resources\n", same ? "ok  " : "FAIL",
                fromWindows.size(), fromOurs.size());
    for (auto& r : fromWindows)
        if (r.type.isId && r.type.id == 10) std::printf("  RCDATA %s (UpdateResourceW)\n", idText(r.name).c_str());
    printHeaders("UpdateResourceW", readFile(windowsCopy));
    printHeaders("Pe.cpp", image);

    // Windows maps the Pe.cpp image and updates it again.
    HMODULE m = LoadLibraryExW(oursCopy.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) fail("LoadLibraryExW(DONT_RESOLVE_DLL_REFERENCES) on the Pe.cpp image: " + std::to_string(GetLastError()));
    else FreeLibrary(m);
    h = BeginUpdateResourceW(oursCopy.c_str(), FALSE);
    std::string again = "again";
    if (!h || !UpdateResourceW(h, RT_RCDATA, L"AGAIN", 0, again.data(), DWORD(again.size())) || !EndUpdateResourceW(h, FALSE))
        fail("UpdateResourceW on the Pe.cpp image: " + std::to_string(GetLastError()));
    m = LoadLibraryExW(oursCopy.c_str(), nullptr, DONT_RESOLVE_DLL_REFERENCES);
    if (!m) fail("LoadLibraryExW after UpdateResourceW on the Pe.cpp image");
    else FreeLibrary(m);
    DWORD headerSum = 0, computed = 0;
    MapFileAndCheckSumW(windowsCopy.c_str(), &headerSum, &computed);
    std::printf("  UpdateResourceW's CheckSum field 0x%lx, computed 0x%lx\n", headerSum, computed);
}

void compareErrors(const fs::path& work, const fs::path& cahost) {
    auto txt = work / "plain.txt";
    writeFile(txt, "hello\n");
    DWORD handle = 0;
    SetLastError(0);
    if (GetFileVersionInfoSizeW(txt.c_str(), &handle) != 0 || GetLastError() != ERROR_RESOURCE_DATA_NOT_FOUND)
        fail("GetFileVersionInfoSizeW(text file): last error " + std::to_string(GetLastError()) +
             " (the porting tests expect ERROR_RESOURCE_DATA_NOT_FOUND)");
    auto bare = work / "no-version.dll";
    fs::copy_file(cahost, bare, fs::copy_options::overwrite_existing);
    HANDLE h = BeginUpdateResourceW(bare.c_str(), FALSE);
    UpdateResourceW(h, MAKEINTRESOURCEW(16), MAKEINTRESOURCEW(1), MAKELANGID(LANG_ENGLISH, SUBLANG_ENGLISH_US), nullptr, 0);
    EndUpdateResourceW(h, FALSE);
    SetLastError(0);
    if (GetFileVersionInfoSizeW(bare.c_str(), &handle) != 0 || GetLastError() != ERROR_RESOURCE_TYPE_NOT_FOUND)
        fail("GetFileVersionInfoSizeW(DLL without a version): last error " + std::to_string(GetLastError()) +
             " (the porting tests expect ERROR_RESOURCE_TYPE_NOT_FOUND)");
    SetLastError(0);
    if (LoadLibraryExW(txt.c_str(), nullptr, LOAD_LIBRARY_AS_DATAFILE | LOAD_LIBRARY_AS_IMAGE_RESOURCE) ||
        GetLastError() != ERROR_BAD_EXE_FORMAT)
        fail("LoadLibraryExW(text file): last error " + std::to_string(GetLastError()) +
             " (the porting tests expect ERROR_BAD_EXE_FORMAT)");
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 3) {
        std::fprintf(stderr, "usage: pe_compare <work dir> <CA host DLL> [<DLLs>...]\n");
        return 2;
    }
    fs::path work = argv[1];
    fs::create_directories(work);
    for (int i = 2; i < argc; ++i) compareRead(work, argv[i]);
    compareWrite(work, argv[2]);
    compareErrors(work, argv[2]);
    std::printf("%d failure(s)\n", g_failures);
    return g_failures == 0 ? 0 : 1;
}
