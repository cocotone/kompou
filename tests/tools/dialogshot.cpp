// kompou_dialogshot: shows ONE dialog of a package and records what Windows really draws, for
// comparing `kompou preview` with the real thing. Nothing is installed: the package is opened with
// MsiOpenPackage (a session, not an installation), the dialog is shown with MsiDoAction, and the
// process exits right after the capture.
//
//   kompou_dialogshot <package.msi> <Dialog> <out-prefix> [--cost] [--dpi-aware] [--high-contrast[=Scheme]]
//                    [Property=Value ...]
//
// Writes <out-prefix>.png (the client area of the dialog) and <out-prefix>.json (DPI, client size,
// the font of the dialog, and every control: class, text, client rectangle in px, font).
// --cost runs CostInitialize/FileCost/CostFinalize first (needed by the feature tree and the
// disk usage list). --dpi-aware runs system DPI aware, as msiexec does: on a display scaled to 125 %,
// 150 % or 200 % the capture is then the dialog as users see it there (the JSON gives the DPI); without
// it the dialog is laid out at 96 DPI, the scale `kompou preview` draws by default. --high-contrast turns
// a contrast theme on for the capture (default "High Contrast Black") and off again afterwards: this
// changes the whole desktop for a few seconds.
// Exit codes: 0 captured, 2 usage, 3 no dialog appeared, 4 MSI error.
#include <windows.h>
#include <msi.h>
#include <msiquery.h>
#include <wincodec.h>

#include <cstdio>
#include <string>
#include <vector>

namespace {

std::wstring g_package, g_dialog, g_prefix;

// --high-contrast: the contrast theme is turned on for the capture and back off before the process
// ends (also on Ctrl+C), unless it was on already. The other flags (the shortcut key and its
// confirmation) and the scheme are put back as they were.
bool g_contrastChanged = false;
DWORD g_contrastFlags = 0;
std::wstring g_contrastScheme;

bool setContrast(DWORD flags, const std::wstring& scheme) {
    HIGHCONTRASTW hc{sizeof(hc)};
    std::wstring s = scheme;
    hc.dwFlags = flags;
    hc.lpszDefaultScheme = s.data();
    return SystemParametersInfoW(SPI_SETHIGHCONTRAST, sizeof(hc), &hc, SPIF_SENDCHANGE) != FALSE;
}

void restoreContrast() {
    if (!g_contrastChanged) return;
    g_contrastChanged = false;
    setContrast(g_contrastFlags & ~HCF_HIGHCONTRASTON, g_contrastScheme);
    Sleep(1500);  // let the windows repaint in the normal theme
}

[[noreturn]] void quit(UINT code) {
    restoreContrast();
    ExitProcess(code);
}

BOOL WINAPI onCtrl(DWORD) {
    restoreContrast();
    return FALSE;
}

std::string utf8(const std::wstring& w) {
    if (w.empty()) return {};
    int n = WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), nullptr, 0, nullptr, nullptr);
    std::string s(n, '\0');
    WideCharToMultiByte(CP_UTF8, 0, w.data(), int(w.size()), s.data(), n, nullptr, nullptr);
    return s;
}

std::string json(const std::wstring& w) {
    std::string s = utf8(w), o = "\"";
    for (unsigned char c : s) {
        if (c == '"' || c == '\\') o += '\\', o += char(c);
        else if (c == '\n') o += "\\n";
        else if (c == '\r') o += "\\r";
        else if (c == '\t') o += "\\t";
        else if (c < 0x20) {
            char b[8];
            snprintf(b, sizeof b, "\\u%04x", c);
            o += b;
        } else o += char(c);
    }
    return o + "\"";
}

std::wstring classOf(HWND h) {
    wchar_t b[256] = {};
    GetClassNameW(h, b, 256);
    return b;
}

std::wstring textOf(HWND h) {
    int n = GetWindowTextLengthW(h);
    std::wstring s(n + 1, L'\0');
    GetWindowTextW(h, s.data(), n + 1);
    s.resize(n);
    return s;
}

std::string fontJson(HWND h) {
    HFONT f = (HFONT)SendMessageW(h, WM_GETFONT, 0, 0);
    if (!f) return "null";
    LOGFONTW lf{};
    if (!GetObjectW(f, sizeof lf, &lf)) return "null";
    // Average character width as GDI computes it for dialog units.
    HDC dc = GetDC(h);
    HGDIOBJ old = SelectObject(dc, f);
    TEXTMETRICW tm{};
    GetTextMetricsW(dc, &tm);
    SIZE sz{};
    const wchar_t* alpha = L"ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz";
    GetTextExtentPoint32W(dc, alpha, 52, &sz);
    SelectObject(dc, old);
    ReleaseDC(h, dc);
    char b[160];
    snprintf(b, sizeof b, ", \"height\": %ld, \"weight\": %ld, \"tmHeight\": %ld, \"avgCharWidth\": %.3f}", lf.lfHeight,
             lf.lfWeight, tm.tmHeight, (sz.cx / 26.0 + 1) / 2);
    return "{\"face\": " + json(lf.lfFaceName) + b;
}

struct Found {
    HWND hwnd = nullptr;
};

BOOL CALLBACK findDialog(HWND h, LPARAM l) {
    DWORD pid = 0;
    GetWindowThreadProcessId(h, &pid);
    if (pid != GetCurrentProcessId() || !IsWindowVisible(h)) return TRUE;
    auto c = classOf(h);
    if (c == L"MsiDialogCloseClass" || c == L"MsiDialogNoCloseClass") {
        reinterpret_cast<Found*>(l)->hwnd = h;
        return FALSE;
    }
    return TRUE;
}

struct Child {
    HWND h;
};
BOOL CALLBACK collect(HWND h, LPARAM l) {
    reinterpret_cast<std::vector<HWND>*>(l)->push_back(h);
    return TRUE;
}

bool savePng(HBITMAP bmp, const std::wstring& path) {
    IWICImagingFactory* f = nullptr;
    if (FAILED(CoCreateInstance(CLSID_WICImagingFactory, nullptr, CLSCTX_INPROC_SERVER, IID_PPV_ARGS(&f)))) return false;
    bool ok = false;
    IWICBitmap* wb = nullptr;
    IWICStream* st = nullptr;
    IWICBitmapEncoder* enc = nullptr;
    IWICBitmapFrameEncode* fe = nullptr;
    if (SUCCEEDED(f->CreateBitmapFromHBITMAP(bmp, nullptr, WICBitmapIgnoreAlpha, &wb)) && SUCCEEDED(f->CreateStream(&st)) &&
        SUCCEEDED(st->InitializeFromFilename(path.c_str(), GENERIC_WRITE)) &&
        SUCCEEDED(f->CreateEncoder(GUID_ContainerFormatPng, nullptr, &enc)) &&
        SUCCEEDED(enc->Initialize(st, WICBitmapEncoderNoCache)) && SUCCEEDED(enc->CreateNewFrame(&fe, nullptr)) &&
        SUCCEEDED(fe->Initialize(nullptr)) && SUCCEEDED(fe->WriteSource(wb, nullptr)) && SUCCEEDED(fe->Commit()) &&
        SUCCEEDED(enc->Commit()))
        ok = true;
    for (IUnknown* u : std::initializer_list<IUnknown*>{fe, enc, st, wb, f})
        if (u) u->Release();
    return ok;
}

DWORD WINAPI watcher(void*) {
    CoInitializeEx(nullptr, COINIT_MULTITHREADED);
    Found found;
    for (int i = 0; i < 300 && !found.hwnd; ++i) {
        Sleep(100);
        EnumWindows(findDialog, reinterpret_cast<LPARAM>(&found));
    }
    if (!found.hwnd) {
        fprintf(stderr, "kompou_dialogshot: no dialog appeared\n");
        quit(3);
    }
    Sleep(1200);  // let the dialog and its bitmaps paint
    HWND d = found.hwnd;
    // Paint everything once more (a transparent text over a bitmap could be missing from the first frames).
    RedrawWindow(d, nullptr, nullptr, RDW_INVALIDATE | RDW_ERASE | RDW_ALLCHILDREN | RDW_UPDATENOW);
    Sleep(400);
    RECT rc{};
    GetClientRect(d, &rc);
    int w = rc.right, h = rc.bottom;

    HDC screen = GetDC(nullptr);
    HDC mem = CreateCompatibleDC(screen);
    HBITMAP bmp = CreateCompatibleBitmap(screen, w, h);
    HGDIOBJ old = SelectObject(mem, bmp);
    PrintWindow(d, mem, PW_CLIENTONLY | 2 /* PW_RENDERFULLCONTENT */);
    SelectObject(mem, old);
    bool saved = savePng(bmp, g_prefix + L".png");
    DeleteObject(bmp);
    DeleteDC(mem);
    ReleaseDC(nullptr, screen);

    std::vector<HWND> children;
    EnumChildWindows(d, collect, reinterpret_cast<LPARAM>(&children));
    GUITHREADINFO gui{sizeof(gui)};
    GetGUIThreadInfo(GetWindowThreadProcessId(d, nullptr), &gui);
    std::string j = "{\n  \"dialog\": " + json(g_dialog) + ",\n  \"title\": " + json(textOf(d)) +
                    ",\n  \"focus\": " + std::to_string(gui.hwndFocus ? GetDlgCtrlID(gui.hwndFocus) : 0) +
                    ",\n  \"dpi\": " + std::to_string(GetDpiForWindow(d)) + ",\n  \"systemDpi\": " +
                    std::to_string(GetDpiForSystem()) + ",\n  \"client\": [" + std::to_string(w) + ", " + std::to_string(h) +
                    "],\n  \"font\": " + fontJson(d) + ",\n  \"controls\": [";
    bool first = true;
    for (HWND c : children) {
        if (GetParent(c) != d) continue;  // direct children only (skip the parts of combo boxes etc.)
        RECT r{};
        GetWindowRect(c, &r);
        MapWindowPoints(nullptr, d, reinterpret_cast<POINT*>(&r), 2);
        char b[260];
        snprintf(b, sizeof b,
                 ", \"rect\": [%ld, %ld, %ld, %ld], \"visible\": %s, \"enabled\": %s, \"id\": %d, \"style\": \"0x%08lX\", "
                 "\"exStyle\": \"0x%08lX\"",
                 r.left, r.top, r.right - r.left, r.bottom - r.top, IsWindowVisible(c) ? "true" : "false",
                 IsWindowEnabled(c) ? "true" : "false", GetDlgCtrlID(c), DWORD(GetWindowLongW(c, GWL_STYLE)),
                 DWORD(GetWindowLongW(c, GWL_EXSTYLE)));
        j += std::string(first ? "\n" : ",\n") + "    {\"class\": " + json(classOf(c)) + ", \"text\": " + json(textOf(c)) + b +
             ", \"font\": " + fontJson(c) + "}";
        first = false;
    }
    j += "\n  ]\n}\n";
    FILE* fp = _wfopen((g_prefix + L".json").c_str(), L"wb");
    if (fp) {
        fwrite(j.data(), 1, j.size(), fp);
        fclose(fp);
    }
    fprintf(stderr, "kompou_dialogshot: %s %dx%d -> %s.png%s\n", utf8(g_dialog).c_str(), w, h, utf8(g_prefix).c_str(),
            saved ? "" : " (PNG FAILED)");
    fflush(stderr);
    quit(saved ? 0 : 4);  // closes the dialog and the session; nothing was installed
}

} // namespace

int wmain(int argc, wchar_t** argv) {
    if (argc < 4) {
        fprintf(stderr, "usage: kompou_dialogshot <package.msi> <Dialog> <out-prefix> [--cost] [--dpi-aware] "
                        "[--high-contrast[=Scheme]] [Property=Value ...]\n");
        return 2;
    }
    // By default render at 96 DPI (the scale `kompou preview` uses; Windows stretches the window on
    // high-DPI screens). --dpi-aware: at the DPI of the system, as msiexec (dpiAware true) does.
    bool aware = false;
    for (int i = 4; i < argc; ++i) aware = aware || std::wstring(argv[i]) == L"--dpi-aware";
    SetProcessDpiAwarenessContext(aware ? DPI_AWARENESS_CONTEXT_SYSTEM_AWARE : DPI_AWARENESS_CONTEXT_UNAWARE);
    CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
    // Windows Installer wants an absolute path with backslashes.
    wchar_t full[MAX_PATH * 4] = {};
    GetFullPathNameW(argv[1], DWORD(std::size(full)), full, nullptr);
    g_package = full;
    g_dialog = argv[2];
    g_prefix = argv[3];
    bool cost = false;
    std::wstring contrast;  // the scheme for --high-contrast
    std::vector<std::pair<std::wstring, std::wstring>> props;
    for (int i = 4; i < argc; ++i) {
        std::wstring a = argv[i];
        if (a == L"--cost") cost = true;
        else if (a == L"--dpi-aware") continue;
        else if (a == L"--high-contrast") contrast = L"High Contrast Black";
        else if (a.rfind(L"--high-contrast=", 0) == 0) contrast = a.substr(16);
        else if (auto eq = a.find(L'='); eq != std::wstring::npos && eq > 0) props.push_back({a.substr(0, eq), a.substr(eq + 1)});
        else {
            fprintf(stderr, "kompou_dialogshot: unexpected argument '%s'\n", utf8(a).c_str());
            return 2;
        }
    }

    if (!contrast.empty()) {
        HIGHCONTRASTW hc{sizeof(hc)};
        SystemParametersInfoW(SPI_GETHIGHCONTRAST, sizeof(hc), &hc, 0);
        if (!(hc.dwFlags & HCF_HIGHCONTRASTON)) {
            g_contrastFlags = hc.dwFlags;
            g_contrastScheme = hc.lpszDefaultScheme ? hc.lpszDefaultScheme : L"";
            SetConsoleCtrlHandler(onCtrl, TRUE);
            if (!setContrast(hc.dwFlags | HCF_HIGHCONTRASTON, contrast)) {
                fprintf(stderr, "kompou_dialogshot: could not turn on high contrast (%lu)\n", GetLastError());
                return 4;
            }
            g_contrastChanged = true;
            Sleep(3000);  // the theme change reaches every window
        }
    }

    MsiSetInternalUI(INSTALLUILEVEL_FULL, nullptr);
    MSIHANDLE h = 0;
    UINT rc = MsiOpenPackageExW(g_package.c_str(), 0, &h);
    if (rc != ERROR_SUCCESS) {
        fprintf(stderr, "kompou_dialogshot: MsiOpenPackageEx failed (%u)\n", rc);
        restoreContrast();
        return 4;
    }
    for (auto& [k, v] : props) MsiSetPropertyW(h, k.c_str(), v.c_str());
    if (cost)
        for (const wchar_t* a : {L"CostInitialize", L"FileCost", L"CostFinalize"})
            if ((rc = MsiDoActionW(h, a)) != ERROR_SUCCESS) {
                fprintf(stderr, "kompou_dialogshot: %s failed (%u)\n", utf8(a).c_str(), rc);
                restoreContrast();
                return 4;
            }
    CreateThread(nullptr, 0, watcher, nullptr, 0, nullptr);
    rc = MsiDoActionW(h, g_dialog.c_str());
    if (rc == ERROR_SUCCESS) {
        // A modeless dialog (progress) stays open after MsiDoAction returns: keep its window alive until
        // the watcher has captured it (the watcher ends the process).
        MSG msg;
        for (DWORD start = GetTickCount(); GetTickCount() - start < 30000;) {
            while (PeekMessageW(&msg, nullptr, 0, 0, PM_REMOVE)) {
                TranslateMessage(&msg);
                DispatchMessageW(&msg);
            }
            Sleep(20);
        }
    }
    // Only reached when the dialog closed by itself before the capture.
    fprintf(stderr, "kompou_dialogshot: MsiDoAction(%s) returned %u before the capture\n", utf8(g_dialog).c_str(), rc);
    MsiCloseHandle(h);
    restoreContrast();
    return 3;
}
