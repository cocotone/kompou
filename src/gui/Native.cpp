#include "gui/Native.h"

#include "core/Process.h"
#include "core/Text.h"

#include <windows.h>
#include <dwmapi.h>
#include <shellapi.h>
#include <shlobj.h>
#include <shobjidl.h>

#include <chrono>
#include <cstdio>
#include <filesystem>
#include <functional>
#include <utility>

namespace fs = std::filesystem;

namespace kompou::gui {

namespace {

template <typename T>
struct ComPtr {
    T* p = nullptr;
    ~ComPtr() {
        if (p) p->Release();
    }
    T** put() { return &p; }
    T* operator->() const { return p; }
    explicit operator bool() const { return p != nullptr; }
};

/// A program of Windows by its full path: a bare name would be looked for in the current folder first.
std::wstring windowsProgram(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    UINT n = GetWindowsDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(dir, n) + L"\\" + name : std::wstring();
}
std::wstring systemProgram(const wchar_t* name) {
    wchar_t dir[MAX_PATH];
    UINT n = GetSystemDirectoryW(dir, MAX_PATH);
    return n && n < MAX_PATH ? std::wstring(dir, n) + L"\\" + name : std::wstring();
}

} // namespace

std::optional<std::string> showOpenDialog(void* owner, FileDialogKind kind, const std::string& initialDir,
                                          const std::vector<std::string>& places) {
    ComPtr<IFileOpenDialog> dlg;
    if (FAILED(CoCreateInstance(CLSID_FileOpenDialog, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(dlg.put()))))
        return std::nullopt;

    // No "All files" for definitions and packages: the page opens nothing else (app.js, fileKind).
    std::vector<COMDLG_FILTERSPEC> filters;
    switch (kind) {
        case FileDialogKind::Definition:
            filters = {{L"Package definitions (*.ts;*.js;*.json)", L"*.ts;*.mts;*.cts;*.js;*.mjs;*.cjs;*.json"}};
            dlg->SetTitle(L"Open a package definition");
            break;
        case FileDialogKind::Package:
            filters = {{L"Windows Installer packages (*.msi)", L"*.msi"}};
            dlg->SetTitle(L"Open a Windows Installer package");
            break;
        case FileDialogKind::AnyFile:
            filters = {{L"Programs (*.exe)", L"*.exe"}, {L"All files", L"*.*"}};
            break;
        case FileDialogKind::Practice:
            filters = {{L"Practices (*.json)", L"*.json"}};
            dlg->SetTitle(L"Add a practice");
            break;
        case FileDialogKind::Folder:
            dlg->SetTitle(L"Choose a folder");
            break;
    }
    if (!filters.empty()) dlg->SetFileTypes(UINT(filters.size()), filters.data());
    DWORD flags = 0;
    dlg->GetOptions(&flags);
    if (kind == FileDialogKind::Folder) flags |= FOS_PICKFOLDERS;
    // FOS_NOCHANGEDIR: the folder of the opened file does not become the current folder, where Windows looks for DLLs.
    dlg->SetOptions(flags | FOS_NOCHANGEDIR | FOS_FORCEFILESYSTEM | FOS_FILEMUSTEXIST | FOS_PATHMUSTEXIST);

    if (!initialDir.empty()) {
        ComPtr<IShellItem> folder;
        if (SUCCEEDED(SHCreateItemFromParsingName(widen(initialDir).c_str(), nullptr, IID_PPV_ARGS(folder.put()))))
            dlg->SetFolder(folder.p);
    }
    // The recent folders at the top of the navigation pane, in their order (each FDAP_TOP goes above the last).
    for (auto it = places.rbegin(); it != places.rend(); ++it) {
        ComPtr<IShellItem> place;
        if (SUCCEEDED(SHCreateItemFromParsingName(widen(*it).c_str(), nullptr, IID_PPV_ARGS(place.put()))))
            dlg->AddPlace(place.p, FDAP_TOP);
    }
    if (FAILED(dlg->Show(static_cast<HWND>(owner)))) return std::nullopt;
    ComPtr<IShellItem> item;
    if (FAILED(dlg->GetResult(item.put()))) return std::nullopt;
    PWSTR path = nullptr;
    if (FAILED(item->GetDisplayName(SIGDN_FILESYSPATH, &path)) || !path) return std::nullopt;
    std::string result = narrow(path);
    CoTaskMemFree(path);
    return result;
}

void shellOpen(const std::string& target) {
    ShellExecuteW(nullptr, L"open", widen(target).c_str(), nullptr, nullptr, SW_SHOWNORMAL);
}

void revealInExplorer(const std::string& path) {
    std::wstring args = L"/select,\"" + widen(path) + L"\"";
    ShellExecuteW(nullptr, L"open", windowsProgram(L"explorer.exe").c_str(), args.c_str(), nullptr, SW_SHOWNORMAL);
}

void openInEditor(const std::string& path, int line) {
    std::string code = findOnPath("code.cmd");
    if (!code.empty()) {
        // code.cmd is a batch file; run it hidden through cmd.exe.
        std::wstring args = L"/d /c \"\"" + widen(code) + L"\" -g \"" + widen(path) + L":" + std::to_wstring(line > 0 ? line : 1) + L"\"\"";
        ShellExecuteW(nullptr, L"open", systemProgram(L"cmd.exe").c_str(), args.c_str(), nullptr, SW_HIDE);
        return;
    }
    auto file = widen(path);
    if (reinterpret_cast<INT_PTR>(ShellExecuteW(nullptr, L"edit", file.c_str(), nullptr, nullptr, SW_SHOWNORMAL)) > 32) return;
    ShellExecuteW(nullptr, L"open", systemProgram(L"notepad.exe").c_str(), (L"\"" + file + L"\"").c_str(), nullptr, SW_SHOWNORMAL);
}

long long fileTimeMs(const std::string& path) {
    WIN32_FILE_ATTRIBUTE_DATA a{};
    if (!GetFileAttributesExW(widen(path).c_str(), GetFileExInfoStandard, &a)) return -1;
    ULARGE_INTEGER t;
    t.LowPart = a.ftLastWriteTime.dwLowDateTime;
    t.HighPart = a.ftLastWriteTime.dwHighDateTime;
    // FILETIME counts 100 ns intervals since 1601-01-01.
    return static_cast<long long>((t.QuadPart - 116444736000000000ULL) / 10000ULL);
}

void setWindowIcon(void* window) {
    auto hwnd = static_cast<HWND>(window);
    UINT dpi = GetDpiForWindow(hwnd);
    auto load = [dpi](int metricX, int metricY) {
        return static_cast<HICON>(LoadImageW(GetModuleHandleW(nullptr), MAKEINTRESOURCEW(1), IMAGE_ICON,
                                             GetSystemMetricsForDpi(metricX, dpi),
                                             GetSystemMetricsForDpi(metricY, dpi), LR_DEFAULTCOLOR));
    };
    if (HICON large = load(SM_CXICON, SM_CYICON))
        SendMessageW(hwnd, WM_SETICON, ICON_BIG, reinterpret_cast<LPARAM>(large));
    if (HICON little = load(SM_CXSMICON, SM_CYSMICON))
        SendMessageW(hwnd, WM_SETICON, ICON_SMALL, reinterpret_cast<LPARAM>(little));
}

bool systemUsesDarkTheme() {
    DWORD light = 1, size = sizeof(light);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Themes\\Personalize",
                     L"AppsUseLightTheme", RRF_RT_REG_DWORD, nullptr, &light, &size) != ERROR_SUCCESS)
        return false;
    return light == 0;
}

void setWindowTheme(void* window, bool dark, bool /*chosen: the page tells every change*/) {
    auto hwnd = static_cast<HWND>(window);
    if (!hwnd) return;
    // DWMWA_USE_IMMERSIVE_DARK_MODE is 20 from Windows 10 20H1 on and 19 before it.
    BOOL value = dark ? TRUE : FALSE;
    if (FAILED(DwmSetWindowAttribute(hwnd, 20, &value, sizeof(value)))) DwmSetWindowAttribute(hwnd, 19, &value, sizeof(value));
    // DWMWA_CAPTION_COLOR (35), Windows 11 only; earlier versions ignore it. The colours are
    // --base in style.css (SolidBackgroundFillColorBase).
    COLORREF caption = dark ? RGB(0x20, 0x20, 0x20) : RGB(0xf3, 0xf3, 0xf3);
    DwmSetWindowAttribute(hwnd, 35, &caption, sizeof(caption));
}

namespace {

WNDPROC windowProcedure = nullptr;  // choc's
std::function<bool()> unsavedChanges;

LRESULT CALLBACK closingProcedure(HWND hwnd, UINT message, WPARAM wParam, LPARAM lParam) {
    if (message == WM_CLOSE && unsavedChanges() && !confirmDiscard(hwnd, closeQuestion)) return 0;
    return CallWindowProcW(windowProcedure, hwnd, message, wParam, lParam);
}

} // namespace

bool confirmDiscard(void* window, const std::string& question) {
    static bool asking = false;
    if (asking) return false;
    asking = true;
    // The message box gives the focus back to the window, not to the page in it.
    HWND focus = GetFocus();
    bool discard = MessageBoxW(static_cast<HWND>(window), widen(question).c_str(), L"Kompou",
                               MB_ICONWARNING | MB_YESNO | MB_DEFBUTTON2) == IDYES;
    if (focus) SetFocus(focus);
    asking = false;
    return discard;
}

void askBeforeClosing(void* window, std::function<bool()> unsaved) {
    unsavedChanges = std::move(unsaved);
    windowProcedure = reinterpret_cast<WNDPROC>(
        SetWindowLongPtrW(static_cast<HWND>(window), GWLP_WNDPROC, reinterpret_cast<LONG_PTR>(closingProcedure)));
}

std::vector<std::string> systemAccentPalette() {
    // Eight RGBA entries: Light3, Light2, Light1, Accent, Dark1, Dark2, Dark3 and an unused grey.
    BYTE palette[32] = {};
    DWORD size = sizeof(palette);
    if (RegGetValueW(HKEY_CURRENT_USER, L"Software\\Microsoft\\Windows\\CurrentVersion\\Explorer\\Accent",
                     L"AccentPalette", RRF_RT_REG_BINARY, nullptr, palette, &size) != ERROR_SUCCESS ||
        size < 28)
        return {};
    std::vector<std::string> colours;
    for (int i = 0; i < 7; ++i) {
        char hex[8];
        std::snprintf(hex, sizeof(hex), "#%02x%02x%02x", palette[i * 4], palette[i * 4 + 1], palette[i * 4 + 2]);
        colours.push_back(hex);
    }
    return colours;
}

} // namespace kompou::gui
