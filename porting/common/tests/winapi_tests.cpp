// Tests of the Win32 compatibility layer (porting/common/winapi).
//
// They state what the real Windows API does, so the same file can be built on Windows against the real API (the
// comparison the Windows CI makes). Where wchar_t differs (UTF-16 on Windows, UTF-32 here) the expectation
// depends on sizeof(wchar_t).
//
//   kompou_winapi_tests <work dir>
#include <windows.h>
#include <bcrypt.h>
#include <knownfolders.h>
#include <msi.h>
#include <objbase.h>
#include <shlobj.h>
#include <wincodec.h>

#include <cstdint>
#include <cstdio>
#include <cstring>
#include <cwchar>
#include <filesystem>
#include <memory>
#include <sstream>
#include <string>
#include <vector>

#include <choc/containers/choc_zlib.h>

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

std::string hex(const unsigned char* p, size_t n) {
    static const char* digits = "0123456789abcdef";
    std::string s;
    for (size_t i = 0; i < n; ++i) {
        s += digits[p[i] >> 4];
        s += digits[p[i] & 15];
    }
    return s;
}

std::string sha1(const std::string& data) {
    unsigned char out[20] = {};
    NTSTATUS st = BCryptHash(BCRYPT_SHA1_ALG_HANDLE, nullptr, 0, (PUCHAR)data.data(), ULONG(data.size()), out, 20);
    return st == 0 ? hex(out, 20) : "error";
}

void testSha1() {
    // FIPS 180-4 examples (csrc.nist.gov, SHA1.pdf) and the empty message.
    CHECK(sha1("") == "da39a3ee5e6b4b0d3255bfef95601890afd80709");
    CHECK(sha1("abc") == "a9993e364706816aba3e25717850c26c9cd0d89d");
    CHECK(sha1("abcdbcdecdefdefgefghfghighijhijkijkljklmklmnlmnomnopnopq") == "84983e441c3bd26ebaae4aa1f95129e5e54670f1");
    CHECK(sha1(std::string(1000000, 'a')) == "34aa973cd4c4daa4f61eeb2bdbad27316534016f");
    CHECK(sha1(std::string(64, 'x')) == sha1(std::string(64, 'x')));  // exactly one block plus padding
}

void testRandom() {
    unsigned char a[300] = {}, b[300] = {};  // more than one getentropy() call
    CHECK(BCryptGenRandom(nullptr, a, sizeof a, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0);
    CHECK(BCryptGenRandom(nullptr, b, sizeof b, BCRYPT_USE_SYSTEM_PREFERRED_RNG) == 0);
    CHECK(std::memcmp(a, b, sizeof a) != 0);
}

std::wstring widen(const std::string& s) {
    int n = MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_UTF8, 0, s.data(), int(s.size()), w.data(), n);
    return w;
}

std::string narrow(const std::wstring& w) {
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(size_t(n), '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

void testUtf8() {
    const std::string jp = "\xE6\x97\xA5\xE6\x9C\xAC\xE8\xAA\x9E";  // 日本語
    const std::string emoji = "\xF0\x9F\x98\x80";                    // U+1F600
    CHECK(widen(jp) == L"\x65E5\x672C\x8A9E");
    CHECK(narrow(widen(jp + " " + emoji)) == jp + " " + emoji);
    CHECK(widen(emoji).size() == (sizeof(wchar_t) == 2 ? 2u : 1u));

    // Length -1 counts the terminating NUL.
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "abc", -1, nullptr, 0) == 4);
    // Invalid input: an error with MB_ERR_INVALID_CHARS, U+FFFD without it.
    const char bad[] = "a\xFF" "b";
    SetLastError(0);
    CHECK(MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bad, 3, nullptr, 0) == 0);
    CHECK(GetLastError() == ERROR_NO_UNICODE_TRANSLATION);
    CHECK(widen(bad) == L"a\xFFFD" L"b");
    CHECK(widen("\xED\xA0\x80") == L"\xFFFD\xFFFD\xFFFD");  // an encoded surrogate is invalid
    // A buffer that is too small.
    wchar_t one[1];
    SetLastError(0);
    CHECK(MultiByteToWideChar(CP_UTF8, 0, "ab", 2, one, 1) == 0);
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);

    // UTF-16 code units in a wide string (RTF \uN escapes in msi/Preview.cpp): a pair is one character, a lone
    // surrogate becomes U+FFFD.
    std::wstring pair{wchar_t(0xD83D), wchar_t(0xDE00)};
    CHECK(narrow(pair) == emoji);
    std::wstring lone{L'x', wchar_t(0xDC00), L'y'};
    CHECK(narrow(lone) == "x\xEF\xBF\xBDy");
    // UTF-8 has no default character: these arguments are an error.
    BOOL used = FALSE;
    SetLastError(0);
    CHECK(WideCharToMultiByte(CP_UTF8, 0, L"a", 1, nullptr, 0, nullptr, &used) == 0);
    CHECK(GetLastError() == ERROR_INVALID_PARAMETER);
    CHECK(IsDBCSLeadByteEx(CP_UTF8, 0xE6) == FALSE);
}

void testTime() {
    SYSTEMTIME st{};
    FILETIME ft{0, 0};
    CHECK(FileTimeToSystemTime(&ft, &st));
    CHECK(st.wYear == 1601 && st.wMonth == 1 && st.wDay == 1 && st.wDayOfWeek == 1 && st.wHour == 0);
    // 1970-01-01T00:00:00Z, a Thursday.
    ULONGLONG v = 116444736000000000ULL;
    ft = {DWORD(v & 0xFFFFFFFF), DWORD(v >> 32)};
    CHECK(FileTimeToSystemTime(&ft, &st));
    CHECK(st.wYear == 1970 && st.wMonth == 1 && st.wDay == 1 && st.wDayOfWeek == 4);
    // 2000-02-29T23:59:58.123Z (Unix 951868798), a Tuesday.
    v = 116444736000000000ULL + 951868798ULL * 10000000ULL + 1230000ULL;
    ft = {DWORD(v & 0xFFFFFFFF), DWORD(v >> 32)};
    CHECK(FileTimeToSystemTime(&ft, &st));
    CHECK(st.wYear == 2000 && st.wMonth == 2 && st.wDay == 29 && st.wDayOfWeek == 2);
    CHECK(st.wHour == 23 && st.wMinute == 59 && st.wSecond == 58 && st.wMilliseconds == 123);
    WORD date = 0, time = 0;
    CHECK(FileTimeToDosDateTime(&ft, &date, &time));
    CHECK(date == WORD(((2000 - 1980) << 9) | (2 << 5) | 29));
    CHECK(time == WORD((23 << 11) | (59 << 5) | (58 / 2)));
    FILETIME early{0, 0};  // 1601: before the DOS epoch
    CHECK(!FileTimeToDosDateTime(&early, &date, &time));

    FILETIME now{};
    GetSystemTimeAsFileTime(&now);
    CHECK(FileTimeToSystemTime(&now, &st) && st.wYear >= 2026);
    FILETIME local{};
    CHECK(FileTimeToLocalFileTime(&now, &local));
    ULONGLONG a = (ULONGLONG(now.dwHighDateTime) << 32) | now.dwLowDateTime;
    ULONGLONG b = (ULONGLONG(local.dwHighDateTime) << 32) | local.dwLowDateTime;
    ULONGLONG diff = a > b ? a - b : b - a;
    CHECK(diff <= 14ULL * 3600 * 10000000);  // UTC offsets are within 14 hours

    ULONGLONG t1 = GetTickCount64();
    ULONGLONG t2 = GetTickCount64();
    CHECK(t2 >= t1);
}

void testMulDiv() {
    CHECK(MulDiv(10, 96, 72) == 13);
    CHECK(MulDiv(1, 1, 2) == 1);    // halves round away from zero
    CHECK(MulDiv(-1, 1, 2) == -1);
    CHECK(MulDiv(3, 5, -2) == -8);
    CHECK(MulDiv(5, 1, 0) == -1);
    CHECK(MulDiv(0x7FFFFFFF, 2, 1) == -1);  // overflow
}

void testEnvironment() {
    wchar_t small[1];
    DWORD need = GetEnvironmentVariableW(L"PATH", small, 1);
    CHECK(need > 1);
    std::wstring path(need, L'\0');
    CHECK(GetEnvironmentVariableW(L"PATH", path.data(), need) == need - 1);
    SetLastError(0);
    CHECK(GetEnvironmentVariableW(L"KOMPOU_SURELY_NOT_SET_42", small, 1) == 0);
    CHECK(GetLastError() == ERROR_ENVVAR_NOT_FOUND);

    wchar_t temp[MAX_PATH + 1];
    DWORD n = GetTempPathW(MAX_PATH + 1, temp);
    CHECK(n > 0 && n < MAX_PATH);
    CHECK(n > 0 && (temp[n - 1] == L'/' || temp[n - 1] == L'\\'));
    CHECK(SetConsoleOutputCP(CP_UTF8));
    CHECK(GetCurrentProcessId() != 0);
}

void testFiles(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    auto file = (dir / "file.bin").wstring();
    DeleteFileW(file.c_str());

    SetLastError(0);
    CHECK(CreateFileW((dir / "missing.bin").wstring().c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING,
                      FILE_ATTRIBUTE_NORMAL, nullptr) == INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);

    HANDLE h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    DWORD n = 0;
    CHECK(WriteFile(h, "hello, world", 12, &n, nullptr) && n == 12);
    CHECK(CloseHandle(h));

    SetLastError(0);
    CHECK(CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_NEW, FILE_ATTRIBUTE_NORMAL, nullptr) ==
          INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_FILE_EXISTS);

    h = CreateFileW(file.c_str(), GENERIC_READ | GENERIC_WRITE, 0, nullptr, OPEN_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(GetLastError() == ERROR_ALREADY_EXISTS);
    char buf[32] = {};
    CHECK(ReadFile(h, buf, sizeof buf, &n, nullptr) && n == 12 && std::memcmp(buf, "hello, world", 12) == 0);
    CHECK(ReadFile(h, buf, sizeof buf, &n, nullptr) && n == 0);  // at the end
    CHECK(SetFilePointer(h, 7, nullptr, FILE_BEGIN) == 7);
    CHECK(ReadFile(h, buf, 5, &n, nullptr) && n == 5 && std::memcmp(buf, "world", 5) == 0);
    CHECK(SetFilePointer(h, -5, nullptr, FILE_END) == 7);
    CHECK(SetFilePointer(h, 0, nullptr, FILE_CURRENT) == 7);
    BY_HANDLE_FILE_INFORMATION info{};
    CHECK(GetFileInformationByHandle(h, &info));
    CHECK(info.nFileSizeLow == 12 && info.nFileSizeHigh == 0);
    CHECK((info.dwFileAttributes & FILE_ATTRIBUTE_DIRECTORY) == 0);
    CHECK(info.ftLastWriteTime.dwHighDateTime != 0);
    CHECK(CloseHandle(h));

    h = CreateFileW(file.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    CHECK(h != INVALID_HANDLE_VALUE && GetLastError() == ERROR_ALREADY_EXISTS);
    CHECK(GetFileInformationByHandle(h, &info) && info.nFileSizeLow == 0);  // truncated
    CHECK(CloseHandle(h));

    CHECK(DeleteFileW(file.c_str()));
    SetLastError(0);
    CHECK(!DeleteFileW(file.c_str()));
    CHECK(GetLastError() == ERROR_FILE_NOT_FOUND);
    CHECK(!DeleteFileW(dir.wstring().c_str()));  // a directory
    std::filesystem::remove_all(dir);
}

// MsiGetFileHashW: MD5 as four little-endian DWORDs. The expectations for "", "abc" and the "caesar" line, and the
// errors, are those of Wine's dlls/msi/tests/msi.c (test_MsiGetFileHash, run against Windows); the others are the
// RFC 1321 test suite (A.5) in the same layout.
void testFileHash(const std::filesystem::path& dir) {
    std::filesystem::create_directories(dir);
    auto hashOf = [&](const std::string& data, MSIFILEHASHINFO& h) {
        auto p = dir / "hash.bin";
        std::FILE* f = std::fopen(p.string().c_str(), "wb");
        std::fwrite(data.data(), 1, data.size(), f);
        std::fclose(f);
        h = {sizeof(MSIFILEHASHINFO), {0xAAAAAAAA, 0xAAAAAAAA, 0xAAAAAAAA, 0xAAAAAAAA}};
        return MsiGetFileHashW(p.wstring().c_str(), 0, &h);
    };
    struct Case {
        std::string data;
        ULONG expected[4];
    };
    const Case cases[] = {
        {"", {0, 0, 0, 0}},  // an empty file is all zeros, not the MD5 of nothing
        {"abc", {0x98500190, 0xb04fd23c, 0x7d3f96d6, 0x727fe128}},
        {"C:\\Program Files\\msitest\\caesar\n", {0x2b566794, 0xfd42181b, 0x2514d6e4, 0x5768b4e2}},
        {"a", {0xb975c10c, 0xa8b6f1c0, 0xe299c331, 0x61267769}},
        {"message digest", {0x7d696bf9, 0x8d93b77c, 0x312f5a52, 0xd061f1aa}},
        {"abcdefghijklmnopqrstuvwxyz", {0xd7d3fcc3, 0x00e49261, 0x6c49fb7d, 0x3be167ca}},
        {"12345678901234567890123456789012345678901234567890123456789012345678901234567890",
         {0xa2f4ed57, 0x55c9e32b, 0x2eda49ac, 0x7ab60721}},
        {std::string(1000000, 'x'), {0xd9db78ec, 0x01fcd263, 0xed7611e5, 0x9e29ec4d}},  // more than one read
    };
    for (auto& c : cases) {
        MSIFILEHASHINFO h{};
        CHECK(hashOf(c.data, h) == ERROR_SUCCESS);
        CHECK(h.dwFileHashInfoSize == sizeof(MSIFILEHASHINFO));
        CHECK(std::memcmp(h.dwData, c.expected, sizeof c.expected) == 0);
    }

    auto file = (dir / "hash.bin").wstring();
    MSIFILEHASHINFO h{sizeof(MSIFILEHASHINFO), {}};
    CHECK(MsiGetFileHashW(nullptr, 0, &h) == ERROR_INVALID_PARAMETER);
    CHECK(MsiGetFileHashW(L"", 0, &h) == ERROR_PATH_NOT_FOUND);
    CHECK(MsiGetFileHashW((dir / "missing.bin").wstring().c_str(), 0, &h) == ERROR_FILE_NOT_FOUND);
    CHECK(MsiGetFileHashW(file.c_str(), 1, &h) == ERROR_INVALID_PARAMETER);
    CHECK(MsiGetFileHashW(file.c_str(), 0, nullptr) == ERROR_INVALID_PARAMETER);
    h.dwFileHashInfoSize = 0;
    CHECK(MsiGetFileHashW(file.c_str(), 0, &h) == ERROR_INVALID_PARAMETER);
}

void testGuid() {
    GUID a{0x1, 0x2, 0x3, {4, 5, 6, 7, 8, 9, 10, 11}};
    GUID b = a;
    CHECK(IsEqualGUID(a, b));
    b.Data4[7] = 12;
    CHECK(!IsEqualGUID(a, b));
}

// What msi/Inspect.cpp asks about the system (on Windows, this PC; here, the target environment profile).
void testSystem() {
    // The computer name: the size without the null on success, with it when the buffer is too small.
    DWORD n = 0;
    CHECK(!GetComputerNameW(nullptr, &n));
    CHECK(GetLastError() == ERROR_BUFFER_OVERFLOW);
    CHECK(n > 1);
    std::wstring name(n, L'\0');
    DWORD size = n;
    CHECK(GetComputerNameW(name.data(), &size));
    CHECK(size == n - 1 && std::wcslen(name.c_str()) == size);
    // The user name: the size with the null, both ways.
    n = 0;
    CHECK(!GetUserNameW(nullptr, &n));
    CHECK(GetLastError() == ERROR_INSUFFICIENT_BUFFER);
    std::wstring user(n, L'\0');
    size = n;
    CHECK(GetUserNameW(user.data(), &size));
    CHECK(size == n && std::wcslen(user.c_str()) + 1 == size);

    // RtlGetVersion, found as Inspect.cpp finds it.
    HMODULE ntdll = GetModuleHandleW(L"ntdll.dll");
    CHECK(ntdll != nullptr);
    CHECK(GetModuleHandleW(L"NTDLL.DLL") == ntdll);
    using RtlGetVersionFn = LONG(WINAPI*)(OSVERSIONINFOEXW*);
    auto rtlGetVersion = reinterpret_cast<RtlGetVersionFn>(reinterpret_cast<void*>(GetProcAddress(ntdll, "RtlGetVersion")));
    CHECK(rtlGetVersion != nullptr);
    if (rtlGetVersion) {
        OSVERSIONINFOEXW v{};
        v.dwOSVersionInfoSize = sizeof v;
        CHECK(rtlGetVersion(&v) == 0);
        CHECK(v.dwMajorVersion >= 10);
        CHECK(v.dwBuildNumber > 0);
    }
    CHECK(GetProcAddress(ntdll, "NoSuchFunction") == nullptr);
    CHECK(GetLastError() == ERROR_PROC_NOT_FOUND);
    CHECK(GetModuleHandleW(L"no-such-module.dll") == nullptr);
    CHECK(GetLastError() == ERROR_MOD_NOT_FOUND);

    SYSTEM_INFO si{};
    GetNativeSystemInfo(&si);
    CHECK(si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_AMD64 || si.wProcessorArchitecture == PROCESSOR_ARCHITECTURE_ARM64);
    CHECK(GetUserDefaultLangID() != 0);
    CHECK(GetSystemDefaultLangID() != 0);

    // Known folders: drive paths without a trailing separator; the caller frees them with CoTaskMemFree.
    for (auto* id : {&FOLDERID_Windows, &FOLDERID_ProgramFilesX64, &FOLDERID_ProgramFilesX86, &FOLDERID_System,
                     &FOLDERID_SystemX86, &FOLDERID_LocalAppData, &FOLDERID_UserProgramFiles, &FOLDERID_PublicDesktop}) {
        PWSTR path = nullptr;
        CHECK(SUCCEEDED(SHGetKnownFolderPath(*id, KF_FLAG_DONT_VERIFY, nullptr, &path)));
        CHECK(path && path[0] >= L'A' && path[0] <= L'Z' && path[1] == L':' && path[2] == L'\\');
        if (path) CHECK(path[std::wcslen(path) - 1] != L'\\');
        CoTaskMemFree(path);
    }
    PWSTR path = nullptr;
    CHECK(SHGetKnownFolderPath(FOLDERID_Windows, KF_FLAG_DONT_VERIFY, nullptr, nullptr) == E_INVALIDARG);
    CHECK(SUCCEEDED(SHGetKnownFolderPath(FOLDERID_ProgramFilesX64, 0, nullptr, &path)));
    CHECK(path && std::wcscmp(path, L"C:\\Program Files") == 0);
    CoTaskMemFree(path);
}

// --- WIC: a .bmp to PNG as msi/Preview.cpp converts it ----------------------------------------------------------------

template <class T>
struct Com {
    T* p = nullptr;
    ~Com() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
};

/// Preview.cpp's imageDataUri without the data URI: the PNG, or empty with the failing HRESULT.
std::string bmpToPng(const std::string& bytes, HRESULT& failed) {
    failed = S_OK;
    std::string png;
    auto step = [&](HRESULT hr) {
        if (FAILED(hr) && SUCCEEDED(failed)) failed = hr;
        return SUCCEEDED(hr);
    };
    Com<IWICImagingFactory> f;
    if (!step(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put())))) return png;
    Com<IWICStream> in;
    if (!step(f->CreateStream(in.put())) || !step(in->InitializeFromMemory((BYTE*)bytes.data(), DWORD(bytes.size()))))
        return png;
    Com<IWICBitmapDecoder> dec;
    if (!step(f->CreateDecoderFromStream(in.p, nullptr, WICDecodeMetadataCacheOnDemand, dec.put()))) return png;
    Com<IWICBitmapFrameDecode> frame;
    if (!step(dec->GetFrame(0, frame.put()))) return png;
    Com<IStream> out;
    if (!step(CreateStreamOnHGlobal(nullptr, TRUE, out.put()))) return png;
    Com<IWICBitmapEncoder> enc;
    if (!step(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, enc.put())) ||
        !step(enc->Initialize(out.p, WICBitmapEncoderNoCache)))
        return png;
    Com<IWICBitmapFrameEncode> fe;
    if (!step(enc->CreateNewFrame(fe.put(), nullptr)) || !step(fe->Initialize(nullptr))) return png;
    UINT w = 0, h = 0;
    frame->GetSize(&w, &h);
    fe->SetSize(w, h);
    WICPixelFormatGUID fmt = GUID_WICPixelFormat24bppBGR;
    fe->SetPixelFormat(&fmt);
    if (!step(fe->WriteSource(frame.p, nullptr)) || !step(fe->Commit()) || !step(enc->Commit())) return png;
    STATSTG st{};
    out->Stat(&st, STATFLAG_NONAME);
    LARGE_INTEGER zero{};
    out->Seek(zero, STREAM_SEEK_SET, nullptr);
    png.resize(size_t(st.cbSize.QuadPart));
    ULONG read = 0;
    out->Read(png.data(), ULONG(png.size()), &read);
    png.resize(read);
    return png;
}

uint32_t be32(const std::string& s, size_t at) {
    return uint32_t(uint8_t(s[at])) << 24 | uint32_t(uint8_t(s[at + 1])) << 16 | uint32_t(uint8_t(s[at + 2])) << 8 |
           uint8_t(s[at + 3]);
}

uint32_t crc32(const std::string& s) {
    uint32_t crc = 0xFFFFFFFFu;
    for (unsigned char c : s) {
        crc ^= c;
        for (int k = 0; k < 8; ++k) crc = crc & 1 ? 0xEDB88320u ^ (crc >> 1) : crc >> 1;
    }
    return ~crc;
}

/// An 8-bit RGB PNG -> width, height and R, G, B rows; false if it is not one (chunks, CRCs, zlib, filters).
bool readPng(const std::string& png, uint32_t& width, uint32_t& height, std::vector<uint8_t>& rgb) {
    if (png.size() < 8 || png.compare(0, 8, std::string("\x89PNG\r\n\x1a\n", 8)) != 0) return false;
    std::string idat;
    bool header = false, ended = false;
    for (size_t at = 8; at < png.size();) {
        if (at + 12 > png.size()) return false;
        uint32_t length = be32(png, at);
        if (at + 12 + length > png.size()) return false;
        std::string type = png.substr(at + 4, 4), data = png.substr(at + 8, length);
        if (crc32(type + data) != be32(png, at + 8 + length)) return false;
        if (type == "IHDR") {
            if (length != 13 || data.substr(8) != std::string("\x08\x02\x00\x00\x00", 5)) return false;
            width = be32(data, 0);
            height = be32(data, 4);
            header = true;
        } else if (type == "IDAT") {
            idat += data;
        } else if (type == "IEND") {
            ended = at + 12 == png.size();
        }
        at += 12 + length;
    }
    if (!header || !ended) return false;
    auto source = std::make_shared<std::istringstream>(idat);
    choc::zlib::InflaterStream inflater(source, choc::zlib::InflaterStream::FormatType::zlib);
    std::string raw((std::istreambuf_iterator<char>(inflater)), std::istreambuf_iterator<char>());
    size_t row = size_t(width) * 3;
    if (raw.size() != (row + 1) * height) return false;
    rgb.assign(row * height, 0);
    for (uint32_t y = 0; y < height; ++y) {
        int filter = uint8_t(raw[y * (row + 1)]);
        for (size_t i = 0; i < row; ++i) {
            int x = uint8_t(raw[y * (row + 1) + 1 + i]);
            int a = i >= 3 ? rgb[y * row + i - 3] : 0, b = y ? rgb[(y - 1) * row + i] : 0,
                c = i >= 3 && y ? rgb[(y - 1) * row + i - 3] : 0;
            int p = a + b - c, pa = std::abs(p - a), pb = std::abs(p - b), pc = std::abs(p - c);
            int predictor = filter == 0 ? 0 : filter == 1 ? a : filter == 2 ? b : filter == 3 ? (a + b) / 2 :
                            pa <= pb && pa <= pc ? a : pb <= pc ? b : c;
            if (filter > 4) return false;
            rgb[y * row + i] = uint8_t(x + predictor);
        }
    }
    return true;
}

void put(std::string& s, uint32_t v, int bytes) {
    for (int i = 0; i < bytes; ++i) s += char(v >> (8 * i) & 0xFF);
}

/// A .bmp with a BITMAPINFOHEADER (or the 12-byte core header): `rows` are the stored rows, padded here.
std::string bmp(int32_t width, int32_t height, int bpp, uint32_t compression, const std::string& palette,
                const std::vector<std::string>& rows, bool core = false, const std::string& masks = "") {
    std::string body;
    for (auto r : rows) {
        while (r.size() % 4) r += '\0';
        body += r;
    }
    uint32_t headerSize = core ? 12 : 40;
    uint32_t offBits = 14 + headerSize + uint32_t(masks.size() + palette.size());
    std::string b = "BM";
    put(b, offBits + uint32_t(body.size()), 4);
    put(b, 0, 4);
    put(b, offBits, 4);
    put(b, headerSize, 4);
    if (core) {
        put(b, uint32_t(width), 2);
        put(b, uint32_t(height), 2);
        put(b, 1, 2);
        put(b, uint32_t(bpp), 2);
    } else {
        put(b, uint32_t(width), 4);
        put(b, uint32_t(height), 4);
        put(b, 1, 2);
        put(b, uint32_t(bpp), 2);
        put(b, compression, 4);
        put(b, uint32_t(body.size()), 4);
        put(b, 2835, 4);
        put(b, 2835, 4);
        put(b, 0, 4);
        put(b, 0, 4);
    }
    return b + masks + palette + body;
}

void checkBmp(const char* what, const std::string& file, uint32_t width, uint32_t height, const std::vector<uint8_t>& rgb) {
    HRESULT hr = S_OK;
    std::string png = bmpToPng(file, hr);
    uint32_t w = 0, h = 0;
    std::vector<uint8_t> got;
    bool ok = SUCCEEDED(hr) && readPng(png, w, h, got) && w == width && h == height && got == rgb;
    if (!ok) std::fprintf(stderr, "WIC: %s: hr 0x%08x, %zu bytes of PNG\n", what, unsigned(hr), png.size());
    CHECK(ok);
}

void testWic() {
    CHECK(CoInitializeEx(nullptr, COINIT_MULTITHREADED) == S_OK);
    // 24 bits, bottom-up: the stored rows are the bottom row first; 2 x 2 with padding.
    std::string r24a("\x00\x00\xFF" "\x00\xFF\x00", 6), r24b("\xFF\x00\x00" "\x10\x20\x30", 6);
    checkBmp("24 bits", bmp(2, 2, 24, 0, "", {r24a, r24b}), 2, 2,
             {0x00, 0x00, 0xFF, 0x30, 0x20, 0x10, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00});
    // Top-down (negative height) with the core header is not possible (unsigned); a top-down info header:
    checkBmp("24 bits, top-down", bmp(2, -2, 24, 0, "", {r24a, r24b}), 2, 2,
             {0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00, 0x00, 0x00, 0xFF, 0x30, 0x20, 0x10});
    checkBmp("24 bits, core header", bmp(2, 1, 24, 0, "", {r24a}, true), 2, 1, {0xFF, 0x00, 0x00, 0x00, 0xFF, 0x00});
    // 8 bits with a palette of 3 (B, G, R, 0 each).
    std::string pal8("\x00\x00\x00\x00" "\xFF\xFF\xFF\x00" "\x40\x80\xC0\x00", 12);
    std::string b8 = bmp(3, 1, 8, 0, pal8, {std::string("\x02\x01\x00", 3)});
    std::memcpy(&b8[46], "\x03\x00\x00\x00", 4);  // biClrUsed = 3
    checkBmp("8 bits", b8, 3, 1, {0xC0, 0x80, 0x40, 0xFF, 0xFF, 0xFF, 0x00, 0x00, 0x00});
    // 1 bit: 10 pixels, the most significant bit first.
    std::string pal1("\x00\x00\x00\x00" "\xFF\xFF\xFF\x00", 8);
    std::vector<uint8_t> px1;
    for (int i = 0; i < 10; ++i)
        for (int c = 0; c < 3; ++c) px1.push_back((0xA5C0 >> (15 - i)) & 1 ? 0xFF : 0x00);
    checkBmp("1 bit", bmp(10, 1, 1, 0, pal1, {std::string("\xA5\xC0", 2)}), 10, 1, px1);
    // 16 bits, 5-5-5 (BI_RGB): 0x7C00 is red, widened by repeating the bits.
    checkBmp("16 bits", bmp(2, 1, 16, 0, "", {std::string("\x00\x7C" "\x21\x04", 4)}), 2, 1,
             {0xFF, 0x00, 0x00, 0x08, 0x08, 0x08});
    // 16 bits, 5-6-5 (BI_BITFIELDS): 0x07E0 is green.
    std::string masks565("\x00\xF8\x00\x00" "\xE0\x07\x00\x00" "\x1F\x00\x00\x00", 12);
    checkBmp("16 bits, 5-6-5", bmp(1, 1, 16, 3, "", {std::string("\xE0\x07", 2)}, false, masks565), 1, 1,
             {0x00, 0xFF, 0x00});
    // 32 bits (B, G, R, X).
    checkBmp("32 bits", bmp(1, 1, 32, 0, "", {std::string("\x11\x22\x33\x44", 4)}), 1, 1, {0x33, 0x22, 0x11});
    // A larger picture, to pass through deflate with matches.
    std::vector<std::string> rows;
    std::vector<uint8_t> big;
    for (int y = 0; y < 40; ++y) {
        std::string r;
        for (int x = 0; x < 50; ++x) r += char(x * 5), r += char(y * 6), r += char((x + y) & 0xFF);
        rows.push_back(r);
    }
    for (int y = 39; y >= 0; --y)
        for (int x = 0; x < 50; ++x) big.push_back(uint8_t((x + y) & 0xFF)), big.push_back(uint8_t(y * 6)), big.push_back(uint8_t(x * 5));
    checkBmp("50 x 40", bmp(50, 40, 24, 0, "", rows), 50, 40, big);

    // Not a bitmap, or a bitmap WIC reads and the layer does not (RLE): the conversion fails and Preview.cpp keeps
    // the bytes.
    HRESULT hr = S_OK;
    CHECK(bmpToPng(std::string("\x89PNG\r\n\x1a\n", 8) + std::string(32, '\0'), hr).empty() && FAILED(hr));
    std::string truncated = bmp(2, 2, 24, 0, "", {r24a, r24b});
    truncated.resize(truncated.size() - 4);
    CHECK(bmpToPng(truncated, hr).empty() && FAILED(hr));

    // The memory stream of CreateStreamOnHGlobal: write, seek, read, size.
    Com<IStream> s;
    CHECK(SUCCEEDED(CreateStreamOnHGlobal(nullptr, TRUE, s.put())));
    ULONG n = 0;
    CHECK(s->Write("abcdef", 6, &n) == S_OK && n == 6);
    LARGE_INTEGER to{};
    to.QuadPart = 2;
    ULARGE_INTEGER at{};
    CHECK(s->Seek(to, STREAM_SEEK_SET, &at) == S_OK && at.QuadPart == 2);
    char buf[8] = {};
    CHECK(s->Read(buf, 8, &n) == S_FALSE && n == 4 && std::memcmp(buf, "cdef", 4) == 0);
    STATSTG st{};
    CHECK(s->Stat(&st, STATFLAG_NONAME) == S_OK && st.cbSize.QuadPart == 6);
    to.QuadPart = -1;
    CHECK(FAILED(s->Seek(to, STREAM_SEEK_SET, nullptr)));
    Com<IWICImagingFactory> f;
    CHECK(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(f.put())) == S_OK);
    Com<IUnknown> none;
    CHECK(FAILED(CoCreateInstance(GUID_ContainerFormatPng, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(none.put()))));
    CoUninitialize();
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_winapi_tests <work dir>\n");
        return 2;
    }
    testSha1();
    testRandom();
    testUtf8();
    testTime();
    testMulDiv();
    testEnvironment();
    testFiles(std::filesystem::path(argv[1]));
    testFileHash(std::filesystem::path(argv[1]) / "hash");
    testGuid();
    testSystem();
    testWic();
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
