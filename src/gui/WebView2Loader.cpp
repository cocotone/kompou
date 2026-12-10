#include "gui/WebView2Loader.h"

#if defined(_M_IX86)

#include <windows.h>
#include <shlobj.h>

#include <filesystem>
#include <string>
#include <string_view>

// The x86 WebView2Loader.dll from the WebView2 SDK, embedded by kompou_embed_text() (src/CMakeLists.txt).
extern const unsigned char kompou_webview2loader_x86[];
extern const unsigned long long kompou_webview2loader_x86_size;

namespace fs = std::filesystem;

namespace kompou::gui {

namespace {

struct File {
    HANDLE h = INVALID_HANDLE_VALUE;
    File() = default;
    File(const File&) = delete;
    File& operator=(const File&) = delete;
    ~File() { close(); }
    void close() {
        if (h != INVALID_HANDLE_VALUE) CloseHandle(h);
        h = INVALID_HANDLE_VALUE;
    }
};

std::string_view embeddedLoader() {
    return {reinterpret_cast<const char*>(kompou_webview2loader_x86), size_t(kompou_webview2loader_x86_size)};
}

fs::path loaderPath() {
    PWSTR dir = nullptr;
    fs::path path;
    if (SUCCEEDED(SHGetKnownFolderPath(FOLDERID_LocalAppData, KF_FLAG_CREATE, nullptr, &dir)))
        path = fs::path(dir) / L"Kompou" / ("WebView2Loader-" KOMPOU_WEBVIEW2_VERSION "-x86.dll");
    CoTaskMemFree(dir);
    return path;
}

/// Opens `path` so that nobody can change, rename or delete it while `file` stays open, and checks
/// that it holds exactly `bytes`.
bool openIfSame(const fs::path& path, std::string_view bytes, File& file) {
    file.close();
    file.h = CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ, nullptr, OPEN_EXISTING, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (file.h == INVALID_HANDLE_VALUE) return false;
    LARGE_INTEGER size{};
    if (!GetFileSizeEx(file.h, &size) || size.QuadPart != static_cast<LONGLONG>(bytes.size())) return false;
    std::string content(bytes.size(), '\0');
    DWORD read = 0;
    if (!ReadFile(file.h, content.data(), DWORD(content.size()), &read, nullptr) || read != content.size()) return false;
    return content == bytes;
}

/// Writes `bytes` to a temporary file next to `path` and moves it over `path`.
void writeFile(const fs::path& path, std::string_view bytes) {
    std::error_code ec;
    fs::create_directories(path.parent_path(), ec);
    fs::path tmp = path;
    tmp += L"." + std::to_wstring(GetCurrentProcessId()) + L".tmp";
    File out;
    out.h = CreateFileW(tmp.c_str(), GENERIC_WRITE, 0, nullptr, CREATE_ALWAYS, FILE_ATTRIBUTE_NORMAL, nullptr);
    if (out.h == INVALID_HANDLE_VALUE) return;
    DWORD written = 0;
    bool ok = WriteFile(out.h, bytes.data(), DWORD(bytes.size()), &written, nullptr) && written == bytes.size();
    out.close();
    if (!ok || !MoveFileExW(tmp.c_str(), path.c_str(), MOVEFILE_REPLACE_EXISTING)) DeleteFileW(tmp.c_str());
}

} // namespace

choc::file::DynamicLibrary loadWebView2LoaderX86() {
    choc::file::DynamicLibrary lib;
    const auto bytes = embeddedLoader();
    const auto path = loaderPath();
    if (path.empty()) return lib;

    File file;
    if (!openIfSame(path, bytes, file)) {
        // Missing, damaged or another version. If another kompou-gui is using the file, it has the
        // same bytes: the move fails and the second check succeeds.
        file.close();
        writeFile(path, bytes);
        if (!openIfSame(path, bytes, file)) return lib;
    }
    // `file` keeps the checked bytes in place until the DLL is mapped. Its imports are system DLLs,
    // so they are looked up in System32 only.
    lib.handle = LoadLibraryExW(path.c_str(), nullptr, LOAD_LIBRARY_SEARCH_SYSTEM32);
    return lib;
}

} // namespace kompou::gui

#endif
