#include "gui/GuiApp.h"

#include "core/Diagnostics.h"
#include "core/JsonWriter.h"
#include "core/Text.h"
#include "frontend/Frontend.h"
#include "gui/Native.h"
#include "gui/WebView2Loader.h"  // before choc_WebView.h
#include "msi/Dump.h"
#include "msi/Inspect.h"
#include "msi/Preview.h"
#include "pipeline/BuildPipeline.h"

#include <choc/gui/choc_DesktopWindow.h>
#include <choc/gui/choc_MessageLoop.h>
#include <choc/gui/choc_WebView.h>
#include <choc/text/choc_JSON.h>

#include <windows.h>

#include <algorithm>
#include <cctype>
#include <chrono>
#include <condition_variable>
#include <cstdlib>
#include <deque>
#include <filesystem>
#include <fstream>
#include <functional>
#include <map>
#include <mutex>
#include <sstream>
#include <thread>

// The page, embedded by kompou_embed_text() (src/CMakeLists.txt).
extern const unsigned char kompou_gui_index_html[];
extern const unsigned long long kompou_gui_index_html_size;
extern const unsigned char kompou_gui_style_css[];
extern const unsigned long long kompou_gui_style_css_size;
extern const unsigned char kompou_gui_app_js[];
extern const unsigned long long kompou_gui_app_js_size;
extern const unsigned char kompou_gui_codemirror_js[];
extern const unsigned long long kompou_gui_codemirror_js_size;
extern const unsigned char kompou_gui_editor_js[];
extern const unsigned long long kompou_gui_editor_js_size;
extern const unsigned char kompou_gui_previewer_js[];
extern const unsigned long long kompou_gui_previewer_js_size;

namespace fs = std::filesystem;
using choc::value::Value;
using choc::value::ValueView;

namespace kompou::gui {

namespace {

std::string_view embedded(const unsigned char* data, unsigned long long size) {
    return {reinterpret_cast<const char*>(data), size_t(size)};
}

std::string argString(const ValueView& args, uint32_t i) {
    if (!args.isArray() || i >= args.size()) return {};
    auto v = args[i];
    return v.isString() ? std::string(v.getString()) : std::string();
}

int64_t argInt(const ValueView& args, uint32_t i) {
    if (!args.isArray() || i >= args.size()) return 0;
    auto v = args[i];
    if (v.isInt() || v.isFloat()) return v.getWithDefault<int64_t>(0);
    return 0;
}

std::string member(const ValueView& obj, const char* name) {
    if (!obj.isObject() || !obj.hasObjectMember(name)) return {};
    auto v = obj[name];
    return v.isString() ? std::string(v.getString()) : std::string();
}

bool memberBool(const ValueView& obj, const char* name) {
    if (!obj.isObject() || !obj.hasObjectMember(name)) return false;
    auto v = obj[name];
    return v.isBool() && v.getBool();
}

std::map<std::string, std::string> memberMap(const ValueView& obj, const char* name) {
    std::map<std::string, std::string> out;
    if (!obj.isObject() || !obj.hasObjectMember(name)) return out;
    auto m = obj[name];
    if (!m.isObject()) return out;
    m.visitObjectMembers([&](std::string_view k, const ValueView& v) {
        if (v.isString()) out[std::string(k)] = std::string(v.getString());
    });
    return out;
}

Value error(const std::string& message) {
    auto o = choc::value::createObject("Error");
    o.addMember("error", choc::value::createString(message));
    return o;
}

const char* severityName(Severity s) {
    return s == Severity::Error ? "error" : s == Severity::Warning ? "warning" : "info";
}

void writeDiagnostics(JsonWriter& w, const Diagnostics& d) {
    w.key("diagnostics").beginArray();
    for (auto& x : d.items) {
        w.beginObject();
        w.field("severity", severityName(x.severity));
        w.field("code", x.code);
        w.field("where", x.where);
        w.field("message", x.message);
        w.field("fix", x.fix);
        w.endObject();
    }
    w.endArray();
}

std::string errorJson(const std::string& code, const std::string& message, const std::string& fix = {}) {
    JsonWriter w;
    w.beginObject();
    w.field("error", message);
    w.field("code", code);
    w.field("fix", fix);
    w.endObject();
    return w.take();
}

/// file:///C:/a%20b/c.ts -> C:\a b\c.ts
std::string fileUriToPath(const std::string& uri) {
    std::string s = uri.substr(5);  // after "file:"
    while (!s.empty() && s[0] == '/') s.erase(0, 1);
    std::string out;
    for (size_t i = 0; i < s.size(); ++i) {
        if (s[i] == '%' && i + 2 < s.size() && isxdigit((unsigned char)s[i + 1]) && isxdigit((unsigned char)s[i + 2])) {
            out += char(std::stoi(s.substr(i + 1, 2), nullptr, 16));
            i += 2;
        } else {
            out += s[i] == '/' ? '\\' : s[i];
        }
    }
    // UNC paths arrive as file://server/share.
    if (out.size() > 1 && out[1] != ':') out = "\\\\" + out;
    return out;
}

bool isDefinitionFile(const fs::path& p) {
    auto name = toLowerAscii(p.filename().u8string());
    if (endsWith(name, ".d.ts") || endsWith(name, ".tables.json") || endsWith(name, ".ir.json")) return false;
    for (auto ext : {".ts", ".mts", ".cts", ".js", ".mjs", ".cjs"})
        if (endsWith(name, ext)) return true;
    return false;
}

} // namespace

struct App::Impl {
    std::string initialPath;
    std::unique_ptr<choc::ui::DesktopWindow> window;
    std::unique_ptr<choc::ui::WebView> webview;
    bool pageBound = false;

    // Results waiting to be fetched by the page (/data/<id>).
    std::mutex resultsMutex;
    std::map<int64_t, std::string> results;

    // One worker thread runs the long jobs in order.
    std::thread worker;
    std::mutex queueMutex;
    std::condition_variable queueCv;
    std::deque<std::function<void()>> queue;
    bool stopping = false;

    ~Impl() {
        {
            std::lock_guard<std::mutex> l(queueMutex);
            stopping = true;
        }
        queueCv.notify_all();
        // A job can take long (ICE validation); the process is about to end, so do not wait.
        if (worker.joinable()) worker.detach();
    }

    void startWorker() {
        worker = std::thread([this] {
            CoInitializeEx(nullptr, COINIT_MULTITHREADED);
            for (;;) {
                std::function<void()> job;
                {
                    std::unique_lock<std::mutex> l(queueMutex);
                    queueCv.wait(l, [&] { return stopping || !queue.empty(); });
                    if (stopping) return;
                    job = std::move(queue.front());
                    queue.pop_front();
                }
                job();
            }
        });
    }

    /// Runs `work` on the worker thread and delivers its JSON result to request `id`.
    void enqueue(int64_t id, std::function<std::string()> work) {
        {
            std::lock_guard<std::mutex> l(queueMutex);
            queue.push_back([this, id, work = std::move(work)] {
                std::string json;
                bool ok = true;
                try {
                    json = work();
                } catch (const FatalError& e) {
                    ok = false;
                    json = errorJson(e.diag.code, e.diag.message, e.diag.fix);
                } catch (const std::exception& e) {
                    ok = false;
                    json = errorJson("KOMPOU9000", e.what(), "This is an internal error; please report it.");
                }
                complete(id, ok, std::move(json));
            });
        }
        queueCv.notify_one();
    }

    /// Stores a result and tells the page (on the message thread) that it is ready.
    void complete(int64_t id, bool ok, std::string json) {
        {
            std::lock_guard<std::mutex> l(resultsMutex);
            results[id] = std::move(json);
        }
        choc::messageloop::postMessage([this, id, ok] {
            if (webview)
                webview->evaluateJavascript("window.kompouHost && kompouHost.complete(" + std::to_string(id) + "," +
                                            (ok ? "true" : "false") + ")");
        });
    }

    void event(const std::string& name, const std::string& json) {
        choc::messageloop::postMessage([this, name, json] {
            if (webview) webview->evaluateJavascript("window.kompouHost && kompouHost.event(" + jsonQuote(name) + "," + json + ")");
        });
    }

    std::optional<choc::ui::WebView::Options::Resource> fetch(const std::string& rawPath) {
        std::string path = rawPath.substr(0, rawPath.find_first_of("?#"));
        using R = choc::ui::WebView::Options::Resource;
        if (path == "/" || path == "/index.html") return R(embedded(kompou_gui_index_html, kompou_gui_index_html_size), "text/html");
        if (path == "/style.css") return R(embedded(kompou_gui_style_css, kompou_gui_style_css_size), "text/css");
        if (path == "/app.js") return R(embedded(kompou_gui_app_js, kompou_gui_app_js_size), "text/javascript");
        if (path == "/codemirror.js")
            return R(embedded(kompou_gui_codemirror_js, kompou_gui_codemirror_js_size), "text/javascript");
        if (path == "/editor.js") return R(embedded(kompou_gui_editor_js, kompou_gui_editor_js_size), "text/javascript");
        if (path == "/previewer.js")
            return R(embedded(kompou_gui_previewer_js, kompou_gui_previewer_js_size), "text/javascript");
        if (startsWith(path, "/data/")) {
            int64_t id = std::atoll(path.c_str() + 6);
            std::lock_guard<std::mutex> l(resultsMutex);
            auto it = results.find(id);
            if (it == results.end()) return std::nullopt;
            R r(it->second, "application/json; charset=utf-8");
            results.erase(it);
            return r;
        }
        return std::nullopt;
    }

    bool allowRequest(const choc::ui::WebView::Options::Request& r) {
        std::string lower = toLowerAscii(r.uri);
        if (startsWith(lower, "file:")) {
            // A file dropped on the page: open it instead of navigating to it.
            event("fileDropped", jsonQuote(fileUriToPath(r.uri)));
            return false;
        }
        if (startsWith(lower, "https://") || startsWith(lower, "http://") || startsWith(lower, "mailto:")) {
            shellOpen(r.uri);
            return false;
        }
        return false;
    }

    // ------------------------------------------------------------------ bindings

    void bindAll(choc::ui::WebView& wv) {
        wv.bind("kompou_init", [this](const ValueView&) -> Value {
            auto o = choc::value::createObject("Init");
            o.addMember("version", choc::value::createString(KOMPOU_VERSION));
            o.addMember("initialPath", choc::value::createString(initialPath));
            std::error_code ec;
            o.addMember("cwd", choc::value::createString(fs::current_path(ec).u8string()));
            auto accent = choc::value::createEmptyArray();
            for (const auto& c : systemAccentPalette()) accent.addArrayElement(choc::value::createString(c));
            o.addMember("accentPalette", accent);
            return o;
        });

        wv.bind("kompou_setTheme", [this](const ValueView& args) -> Value {
            setWindowTheme(window->getWindowHandle(), args.size() > 0 && args[0].isBool() && args[0].getBool());
            return choc::value::createBool(true);
        });

        wv.bind("kompou_setTitle", [this](const ValueView& args) -> Value {
            window->setWindowTitle(argString(args, 0));
            return choc::value::createBool(true);
        });

        wv.bind("kompou_readText", [](const ValueView& args) -> Value {
            std::string path = argString(args, 0);
            std::ifstream f(fs::u8path(path), std::ios::binary);
            if (!f) return error("cannot read " + path);
            std::stringstream ss;
            ss << f.rdbuf();
            std::string text = ss.str();
            if (startsWith(text, "\xEF\xBB\xBF")) text.erase(0, 3);
            auto o = choc::value::createObject("File");
            o.addMember("text", choc::value::createString(text));
            o.addMember("mtime", choc::value::createInt64(fileTimeMs(path)));
            return o;
        });

        wv.bind("kompou_writeText", [](const ValueView& args) -> Value {
            std::string path = argString(args, 0), text = argString(args, 1);
            {
                std::ofstream f(fs::u8path(path), std::ios::binary | std::ios::trunc);
                if (!f) return error("cannot write " + path);
                f << text;
            }
            auto o = choc::value::createObject("Saved");
            o.addMember("mtime", choc::value::createInt64(fileTimeMs(path)));
            return o;
        });

        wv.bind("kompou_stat", [](const ValueView& args) -> Value {
            auto o = choc::value::createObject("Times");
            if (args.isArray() && args.size() > 0 && args[0].isArray()) {
                auto list = args[0];
                for (uint32_t i = 0; i < list.size(); ++i)
                    if (list[i].isString()) {
                        std::string p(list[i].getString());
                        o.addMember(p, choc::value::createInt64(fileTimeMs(p)));
                    }
            }
            return o;
        });

        // The definition files of a project: the entry's folder and two levels below it, without
        // node_modules, hidden folders and generated files.
        wv.bind("kompou_listSources", [](const ValueView& args) -> Value {
            fs::path entry = fs::u8path(argString(args, 0));
            fs::path root = entry.parent_path();
            auto list = choc::value::createEmptyArray();
            std::vector<std::string> found;
            std::error_code ec;
            for (auto it = fs::recursive_directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                 it != fs::recursive_directory_iterator(); it.increment(ec)) {
                if (ec) break;
                auto name = it->path().filename().u8string();
                if (it->is_directory(ec)) {
                    if (name == "node_modules" || startsWith(name, ".") || endsWith(name, "-preview") || it.depth() >= 2)
                        it.disable_recursion_pending();
                    continue;
                }
                if (isDefinitionFile(it->path())) found.push_back(fs::relative(it->path(), root, ec).u8string());
                if (found.size() > 200) break;
            }
            std::sort(found.begin(), found.end());
            for (auto& f : found) list.addArrayElement(choc::value::createString(f));
            return list;
        });

        wv.bind("kompou_findEsbuild", [](const ValueView& args) -> Value {
            std::string entry = argString(args, 0), explicitPath = argString(args, 1);
            std::string dir = entry.empty() ? std::string() : fs::u8path(entry).parent_path().u8string();
            return choc::value::createString(frontend::findEsbuild(explicitPath, dir));
        });

        wv.bind("kompou_openExternal", [](const ValueView& args) -> Value {
            shellOpen(argString(args, 0));
            return choc::value::createBool(true);
        });
        wv.bind("kompou_reveal", [](const ValueView& args) -> Value {
            revealInExplorer(argString(args, 0));
            return choc::value::createBool(true);
        });
        wv.bind("kompou_openInEditor", [](const ValueView& args) -> Value {
            openInEditor(argString(args, 0), int(argInt(args, 1)));
            return choc::value::createBool(true);
        });

        // ---- asynchronous: the first argument is the request id

        wv.bind("kompou_pickFile", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            std::string kind = argString(args, 1), initialDir = argString(args, 2);
            // Show the dialog after this call returns (no modal loop inside a WebView2 event).
            choc::messageloop::postMessage([this, id, kind, initialDir] {
                auto k = kind == "msi" ? FileDialogKind::Package : kind == "exe" ? FileDialogKind::AnyFile : FileDialogKind::Definition;
                auto path = showOpenDialog(window->getWindowHandle(), k, initialDir);
                JsonWriter w;
                w.beginObject().key("path");
                if (path) w.value(*path);
                else w.null();
                w.endObject();
                complete(id, true, w.take());
            });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_build", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            auto req = args.size() > 1 ? args[1] : ValueView();
            pipeline::BuildRequest r;
            r.entry = member(req, "entry");
            r.outputPath = member(req, "output");
            r.esbuildPath = member(req, "esbuild");
            r.validate = memberBool(req, "validate");
            r.baselinePath = member(req, "baseline");
            r.culture = member(req, "culture");
            enqueue(id, [r] {
                auto t0 = std::chrono::steady_clock::now();
                Diagnostics d;
                std::vector<std::string> log;
                pipeline::BuildResult res;
                try {
                    res = pipeline::runBuild(r, d, [&](const std::string& line) { log.push_back(line); });
                } catch (const FatalError& e) {
                    d.add(e.diag);
                }
                auto ms = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now() - t0).count();
                JsonWriter w;
                w.beginObject();
                w.field("ok", res.built && !d.hasErrors());
                w.field("built", res.built);
                w.field("output", res.outputPath);
                w.field("components", res.components);
                w.field("files", res.files);
                w.field("milliseconds", (long long)ms);
                w.key("log").beginArray();
                for (auto& l : log) w.value(l);
                w.endArray();
                writeDiagnostics(w, d);
                w.endObject();
                return w.take();
            });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_inspect", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            std::string path = argString(args, 1);
            auto o = args.size() > 2 ? args[2] : ValueView();
            msi::InspectOptions opt;
            opt.scope = member(o, "scope");
            opt.properties = memberMap(o, "properties");
            enqueue(id, [path, opt] { return msi::inspectPackageJson(path, opt); });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_dialogs", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            std::string path = argString(args, 1), state = argString(args, 2);
            auto o = args.size() > 3 ? args[3] : ValueView();
            auto overrides = memberMap(o, "properties");
            enqueue(id, [path, state, overrides] {
                msi::PreviewOptions opt;
                std::map<std::string, std::string> stateProps;
                msi::previewStateProperties(state.empty() ? "install" : state, stateProps);
                opt.properties = overrides;
                for (auto& [k, v] : stateProps) opt.properties.emplace(k, v);
                JsonWriter w;
                w.beginObject();
                try {
                    auto previews = msi::renderDialogPreviews(path, opt);
                    w.key("dialogs").beginArray();
                    for (auto& p : previews) w.beginObject().field("name", p.name).field("svg", p.svg).endObject();
                    w.endArray();
                } catch (const FatalError& e) {
                    w.key("dialogs").beginArray().endArray();
                    w.field("message", e.diag.message);
                    w.field("code", e.diag.code);
                }
                w.endObject();
                return w.take();
            });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_tables", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            std::string path = argString(args, 1);
            enqueue(id, [path] {
                msi::DumpOptions opt;
                opt.includeVolatile = true;
                return msi::dumpTablesJson(path, opt);
            });
            return choc::value::createBool(true);
        });
    }
};

App::App(std::string initialPath) : impl(std::make_unique<Impl>()) { impl->initialPath = std::move(initialPath); }

App::~App() {
    impl->webview.reset();
    impl->window.reset();
}

namespace {

enum class WebView2Status { Ready, NoLoader, NoRuntime };

/// Checks the two parts WebView2 needs, so that a failure names the right one: the loader DLL
/// (inside this executable, see WebView2Loader.h) and the runtime (part of Windows). choc itself
/// does not tell them apart, and with a loader but no runtime it reports success and stays blank.
WebView2Status checkWebView2() {
    auto loader = CHOC_FIND_WEBVIEW2LOADER_DLL;
    if (!loader) return WebView2Status::NoLoader;
    using GetVersionFn = HRESULT(STDAPICALLTYPE*)(PCWSTR, LPWSTR*);
    auto getVersion = reinterpret_cast<GetVersionFn>(loader.findFunction("GetAvailableCoreWebView2BrowserVersionString"));
    if (!getVersion) return WebView2Status::NoLoader;
    LPWSTR version = nullptr;
    HRESULT hr = getVersion(nullptr, &version);
    bool found = SUCCEEDED(hr) && version != nullptr;
    CoTaskMemFree(version);
    return found ? WebView2Status::Ready : WebView2Status::NoRuntime;
}

void showStartupError(void* owner, const wchar_t* message) {
    MessageBoxW(static_cast<HWND>(owner), message, L"Kompou", MB_ICONERROR | MB_OK);
}

} // namespace

bool App::start() {
    auto& d = *impl;
    switch (checkWebView2()) {
        case WebView2Status::Ready: break;
        case WebView2Status::NoLoader:
            showStartupError(nullptr, L"kompou-gui could not load its WebView2 loader (WebView2Loader.dll), so it cannot start "
                                      L"the Microsoft Edge WebView2 Runtime.\n\n"
                                      L"This is a problem with this copy of kompou-gui, not with Windows. Please report it.");
            return false;
        case WebView2Status::NoRuntime:
            if (MessageBoxW(nullptr,
                            L"kompou-gui needs the Microsoft Edge WebView2 Runtime, which was not found.\n\n"
                            L"It is included in Windows 11 and in up-to-date Windows 10. Open the download page?",
                            L"Kompou", MB_ICONERROR | MB_YESNO) == IDYES)
                shellOpen("https://developer.microsoft.com/microsoft-edge/webview2/");
            return false;
    }

    d.window = std::make_unique<choc::ui::DesktopWindow>(choc::ui::Bounds{100, 100, 1360, 880});
    d.window->setWindowTitle("Kompou");
    setWindowIcon(d.window->getWindowHandle());
    setWindowTheme(d.window->getWindowHandle(), systemUsesDarkTheme());  // the page updates it
    d.window->setResizable(true);
    d.window->setMinimumSize(960, 600);
    d.window->centreWithSize(1360, 880);
    d.window->windowClosed = [] { choc::messageloop::stop(); };

    choc::ui::WebView::Options opts;
#ifndef NDEBUG
    opts.enableDebugMode = true;
#else
    if (const char* dbg = std::getenv("KOMPOU_GUI_DEVTOOLS"); dbg && *dbg == '1') opts.enableDebugMode = true;
#endif
    opts.fetchResource = [&d](const std::string& path) { return d.fetch(path); };
    opts.shouldAllowRequest = [&d](const choc::ui::WebView::Options::Request& r) { return d.allowRequest(r); };
    opts.webviewIsReady = [&d](choc::ui::WebView& wv) {
        if (d.pageBound) return;
        d.pageBound = true;
        d.bindAll(wv);
        // choc navigates to the page before this callback; load it again so that the bindings
        // (installed as document-creation scripts) exist before the page's scripts run.
        wv.navigate({});
    };
    d.webview = std::make_unique<choc::ui::WebView>(opts);
    if (!d.webview->loadedOK()) {
        // The loader and the runtime were found above, so this is something else (for example, no
        // writable folder for WebView2's user data under %APPDATA%).
        showStartupError(d.window->getWindowHandle(),
                         L"kompou-gui could not start the Microsoft Edge WebView2 Runtime, although it is installed.\n\n"
                         L"WebView2 keeps its data in %APPDATA%\\kompou-gui.exe. Check that this folder can be created and written to.");
        return false;
    }
    d.window->setContent(d.webview->getViewHandle());
    d.window->setVisible(true);
    d.window->toFront();
    d.startWorker();
    return true;
}

} // namespace kompou::gui
