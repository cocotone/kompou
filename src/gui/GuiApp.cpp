#include "gui/GuiApp.h"

#include "core/Diagnostics.h"
#include "core/JsonWriter.h"
#include "core/Process.h"
#include "core/Text.h"
#include "frontend/Frontend.h"
#include "gui/Native.h"
#include "gui/WebView2Loader.h"  // before choc_WebView.h
#include "msi/Dump.h"
#include "msi/Inspect.h"
#include "msi/Preview.h"
#include "pipeline/BuildPipeline.h"
#include "practice/Generate.h"
#include "practice/Practices.h"
#include "project/NewProject.h"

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
extern const unsigned char kompou_gui_completion_js[];
extern const unsigned long long kompou_gui_completion_js_size;
extern const unsigned char kompou_gui_completion_worker_js[];
extern const unsigned long long kompou_gui_completion_worker_js_size;
extern const unsigned long long kompou_gui_typescript_js[];  // embedded with WORDS
extern const unsigned long long kompou_gui_typescript_js_size;
extern const unsigned char kompou_gui_editor_js[];
extern const unsigned long long kompou_gui_editor_js_size;
extern const unsigned char kompou_gui_previewer_js[];
extern const unsigned long long kompou_gui_previewer_js_size;
// types/msi.d.ts (kompou_lib), written next to the copies of the examples, and read by the code completion.
extern const unsigned char kompou_types_dts[];
extern const unsigned long long kompou_types_dts_size;

namespace fs = std::filesystem;
using choc::value::Value;
using choc::value::ValueView;

namespace kompou::gui {

namespace {

std::string_view embedded(const unsigned char* data, unsigned long long size) {
    return {reinterpret_cast<const char*>(data), size_t(size)};
}

std::string_view embedded(const unsigned long long* words, unsigned long long size) {
    return {reinterpret_cast<const char*>(words), size_t(size)};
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

/// The system and the CPU this program is built for, with the names of the release files (docs/install.md). They are
/// shown in the About dialog, and the check for updates looks for the package of this system.
#if defined(_WIN32)
constexpr const char* kOs = "Windows";
#elif defined(__APPLE__)
constexpr const char* kOs = "macOS";
#else
constexpr const char* kOs = "Linux";
#endif
#if defined(_M_ARM64) || defined(__aarch64__)
constexpr const char* kArch = "arm64";
#elif defined(_M_X64) || defined(__x86_64__)
constexpr const char* kArch = "x64";
#else
constexpr const char* kArch = "x86";
#endif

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

/// The names in `folder` below `root` (or outside, with ".."), folders with "/" at the end; at most 2000, and none if it
/// cannot be read. Not of an absolute path: a definition being typed must not reach for another computer (\\server\...).
std::vector<std::string> namesInFolder(const fs::path& root, const fs::path& folder) {
    std::vector<std::string> names;
    if (folder.has_root_path()) return names;
    std::error_code ec;
    for (auto it = fs::directory_iterator(root / folder, fs::directory_options::skip_permission_denied, ec);
         !ec && it != fs::directory_iterator() && names.size() < 2000; it.increment(ec)) {
        std::error_code unknown;  // a broken link is listed as a file
        try {
            names.push_back(it->path().filename().u8string() + (it->is_directory(unknown) ? "/" : ""));
        } catch (const std::exception&) {
            // a name that is not valid Unicode cannot be written in a definition
        }
    }
    std::sort(names.begin(), names.end());
    return names;
}

/// The nearest folder of `dir` that exists: the folder itself, else its parent, and so on. Empty if none does.
std::string existingFolder(const std::string& dir) {
    if (dir.empty()) return {};
    std::error_code ec;
    for (fs::path p = fs::u8path(dir); !p.empty(); p = p.parent_path()) {
        if (fs::is_directory(p, ec)) return p.u8string();
        if (p.parent_path() == p) break;
    }
    return {};
}

/// The definition a folder stands for: its installer.ts (what `kompou build` takes there) or another installer.*,
/// else its one definition file. Empty if it has none or several.
std::string definitionInFolder(const fs::path& dir) {
    std::error_code ec;
    for (auto name : {"installer.ts", "installer.mts", "installer.cts", "installer.js", "installer.mjs", "installer.cjs",
                      "installer.json"})
        if (fs::is_regular_file(dir / name, ec)) return (dir / name).u8string();
    std::string only;
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (!it->is_regular_file(ec) || !isDefinitionFile(it->path())) continue;
        if (!only.empty()) return {};
        only = it->path().u8string();
    }
    return only;
}

// ---- the examples of the release (examples/), opened from a copy in the user's Documents folder

/// Whether `dir` is the examples folder of a release or of the source tree: next to it is the msi.d.ts its
/// tsconfig.json files refer to (../../msi.d.ts in a release, ../../types/msi.d.ts in the source tree).
bool isExamplesFolder(const fs::path& dir) {
    std::error_code ec;
    if (!fs::is_directory(dir, ec)) return false;
    return fs::is_regular_file(dir.parent_path() / "msi.d.ts", ec) ||
           fs::is_regular_file(dir.parent_path() / "types" / "msi.d.ts", ec);
}

/// The examples folder: KOMPOU_EXAMPLES, else examples/ next to the program or a folder above it, which finds
///   the Windows zip and the Linux tar.gz   <package>/examples (the program in <package> or <package>/bin)
///   kompou-gui.app (macOS)                Contents/Resources/examples (package.mjs copies them in)
///   the .deb and .rpm packages            /usr/share/kompou/examples (the program in /usr/lib/kompou), as data:
///                                         /usr/share/doc can be left out of an installation (dpkg's path-exclude,
///                                         dnf's nodocs)
///   a build of the source tree            <source>/examples
fs::path findExamplesFolder() {
    // environmentVariable, not getenv: UTF-8 on Windows too (getenv gives the ANSI code page there).
    if (std::string env = environmentVariable("KOMPOU_EXAMPLES"); !env.empty()) {
        fs::path p = fs::u8path(env);
        std::error_code ec;
        return fs::is_directory(p, ec) ? p : fs::path();
    }
    fs::path dir = fs::u8path(executableDir());
    for (int up = 0; up < 6 && !dir.empty(); ++up) {
        for (const fs::path& c : {dir / "examples", dir / "Resources" / "examples", dir / "share" / "kompou" / "examples"})
            if (isExamplesFolder(c)) return c;
        if (dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

/// Where examples are copied to: "Kompou Examples" in the user's Documents folder.
fs::path examplesWorkspace() {
    std::string docs = documentsFolder();
    return docs.empty() ? fs::path() : fs::u8path(docs) / "Kompou Examples";
}

/// The first paragraph of the comment at the top of a definition, as one line: what the example shows. It stops at
/// an empty comment line and at an indented one (a command such as "//   kompou build ...").
std::string leadingComment(const fs::path& file) {
    std::ifstream f(file, std::ios::binary);
    std::string line, out;
    for (int n = 0; n < 40 && std::getline(f, line); ++n) {
        if (!line.empty() && line.back() == '\r') line.pop_back();
        if (n == 0 && startsWith(line, "\xEF\xBB\xBF")) line.erase(0, 3);
        if (startsWith(line, "//")) {
            std::string text = line.substr(2);
            size_t start = text.find_first_not_of(" \t");
            if (start == std::string::npos || start > 1) {
                if (!out.empty()) break;
                continue;
            }
            // Lines of English join with a space; lines of Japanese (non-ASCII on both sides) without one.
            bool joined = !out.empty() && (unsigned char)out.back() >= 0x80 && (unsigned char)text[start] >= 0x80;
            out += (out.empty() || joined ? "" : " ") + text.substr(start);
        } else if (!out.empty()) {
            break;
        } else if (!line.empty() && !startsWith(line, "import ")) {
            break;
        }
    }
    return out;
}

/// The definitions of one example: installer.* first, then the others by name; not the shared modules (_*.ts).
std::vector<fs::path> exampleEntries(const fs::path& dir) {
    std::vector<fs::path> found;
    std::error_code ec;
    for (auto it = fs::directory_iterator(dir, fs::directory_options::skip_permission_denied, ec);
         it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        auto name = it->path().filename().u8string();
        if (it->is_regular_file(ec) && isDefinitionFile(it->path()) && !startsWith(name, "_")) found.push_back(it->path());
    }
    std::sort(found.begin(), found.end(), [](const fs::path& a, const fs::path& b) {
        bool ia = startsWith(a.filename().u8string(), "installer."), ib = startsWith(b.filename().u8string(), "installer.");
        return ia != ib ? ia : a.filename().u8string() < b.filename().u8string();
    });
    return found;
}

/// Copies an example's folder, without what a build left in it (packages, table dumps, logs, previews). The copies
/// are writable whatever the originals were (a disk image, /usr/share/doc).
void copyExampleTree(const fs::path& from, const fs::path& to) {
    fs::create_directories(to);
    for (auto it = fs::recursive_directory_iterator(from); it != fs::recursive_directory_iterator(); ++it) {
        auto name = toLowerAscii(it->path().filename().u8string());
        fs::path target = to / fs::relative(it->path(), from);
        if (it->is_directory()) {
            if (name == "node_modules" || startsWith(name, ".") || endsWith(name, "-preview")) {
                it.disable_recursion_pending();
                continue;
            }
            fs::create_directories(target);
            continue;
        }
        if (endsWith(name, ".msi") || endsWith(name, ".tables.json") || endsWith(name, ".ir.json") || endsWith(name, ".log"))
            continue;
        fs::copy_file(it->path(), target, fs::copy_options::overwrite_existing);
        fs::permissions(target, fs::perms::owner_read | fs::perms::owner_write, fs::perm_options::add);
    }
}

/// { errors: [...] }: why a new project was not made.
Value projectErrors(const std::vector<std::string>& messages) {
    auto o = choc::value::createObject("Failed");
    auto list = choc::value::createEmptyArray();
    for (const auto& m : messages) list.addArrayElement(choc::value::createString(m));
    o.addMember("errors", list);
    return o;
}

/// What the page gets for a new project: { path } of its installer.ts, or { errors }.
Value projectAnswer(const project::Created& created) {
    if (!created.errors.empty()) return projectErrors(created.errors);
    auto o = choc::value::createObject("Created");
    o.addMember("path", choc::value::createString(created.installer));
    return o;
}

/// The copy's tsconfig.json refers to the msi.d.ts of the workspace (one folder up) instead of the release's.
void pointTsconfigAtWorkspace(const fs::path& dir) {
    fs::path tsconfig = dir / "tsconfig.json";
    std::error_code ec;
    if (!fs::is_regular_file(tsconfig, ec)) return;
    std::string text;
    {
        std::ifstream f(tsconfig, std::ios::binary);
        std::stringstream ss;
        ss << f.rdbuf();
        text = ss.str();
    }
    for (std::string from : {"../../types/msi.d.ts", "../../msi.d.ts"})
        for (size_t at; (at = text.find(from)) != std::string::npos;) text.replace(at, from.size(), "../msi.d.ts");
    std::ofstream(tsconfig, std::ios::binary | std::ios::trunc) << text;
}

} // namespace

struct App::Impl {
    std::string initialPath;
    std::unique_ptr<choc::ui::DesktopWindow> window;
    std::unique_ptr<choc::ui::WebView> webview;
    bool pageBound = false;
    bool unsaved = false;  // the Editor has unsaved changes (kompou_setUnsaved)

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
        if (path == "/completion.js")
            return R(embedded(kompou_gui_completion_js, kompou_gui_completion_js_size), "text/javascript");
        if (path == "/completion-worker.js")
            return R(embedded(kompou_gui_completion_worker_js, kompou_gui_completion_worker_js_size), "text/javascript");
        if (path == "/typescript.js")
            return R(embedded(kompou_gui_typescript_js, kompou_gui_typescript_js_size), "text/javascript");
        if (path == "/msi.d.ts") return R(embedded(kompou_types_dts, kompou_types_dts_size), "text/plain; charset=utf-8");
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
            o.addMember("os", choc::value::createString(kOs));
            o.addMember("arch", choc::value::createString(kArch));
            auto targets = choc::value::createEmptyArray();  // what this kompou-gui can build
            for (auto t : pipeline::kTargets)
                if (pipeline::hasTarget(t)) targets.addArrayElement(choc::value::createString(pipeline::targetName(t)));
            o.addMember("targets", targets);
            o.addMember("initialPath", choc::value::createString(initialPath));
            std::error_code ec;
            o.addMember("cwd", choc::value::createString(fs::current_path(ec).u8string()));
            auto accent = choc::value::createEmptyArray();
            for (const auto& c : systemAccentPalette()) accent.addArrayElement(choc::value::createString(c));
            o.addMember("accentPalette", accent);
            return o;
        });

        wv.bind("kompou_setTheme", [this](const ValueView& args) -> Value {
            auto flag = [&](uint32_t i) { return args.size() > i && args[i].isBool() && args[i].getBool(); };
            setWindowTheme(window->getWindowHandle(), flag(0), flag(1));
            return choc::value::createBool(true);
        });

        wv.bind("kompou_setTitle", [this](const ValueView& args) -> Value {
            window->setWindowTitle(argString(args, 0));
            return choc::value::createBool(true);
        });

        wv.bind("kompou_setUnsaved", [this](const ValueView& args) -> Value {
            unsaved = args.size() > 0 && args[0].isBool() && args[0].getBool();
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

        // The names in a folder for the completion of a file's path, folders with "/" at the end. `folder` is as the
        // definition writes it, relative to the entry's folder.
        wv.bind("kompou_listFolder", [](const ValueView& args) -> Value {
            auto list = choc::value::createEmptyArray();
            for (auto& name : namesInFolder(fs::u8path(argString(args, 0)).parent_path(), fs::u8path(argString(args, 1))))
                list.addArrayElement(choc::value::createString(name));
            return list;
        });

        // What a path is, before the page opens it: whether it exists, whether it is a folder, and for a folder the
        // definition it stands for (definitionInFolder).
        wv.bind("kompou_probe", [](const ValueView& args) -> Value {
            fs::path p = fs::u8path(argString(args, 0));
            std::error_code ec;
            auto o = choc::value::createObject("Probe");
            bool directory = fs::is_directory(p, ec);
            o.addMember("exists", choc::value::createBool(directory || fs::is_regular_file(p, ec)));
            o.addMember("directory", choc::value::createBool(directory));
            o.addMember("definition", choc::value::createString(directory ? definitionInFolder(p) : std::string()));
            return o;
        });

        // The examples of the release: one per folder of examples/, with its definitions and what each shows, and
        // whether the user's Documents folder has a copy of it already.
        wv.bind("kompou_examples", [](const ValueView&) -> Value {
            fs::path root = findExamplesFolder(), workspace = examplesWorkspace();
            auto o = choc::value::createObject("Examples");
            o.addMember("root", choc::value::createString(root.u8string()));
            o.addMember("workspace", choc::value::createString(workspace.u8string()));
            auto items = choc::value::createEmptyArray();
            std::vector<fs::path> folders;
            std::error_code ec;
            if (!root.empty())
                for (auto it = fs::directory_iterator(root, fs::directory_options::skip_permission_denied, ec);
                     it != fs::directory_iterator(); it.increment(ec)) {
                    if (ec) break;
                    if (it->is_directory(ec) && !startsWith(it->path().filename().u8string(), ".")) folders.push_back(it->path());
                }
            std::sort(folders.begin(), folders.end());
            for (const auto& folder : folders) {
                auto entries = exampleEntries(folder);
                if (entries.empty()) continue;
                auto item = choc::value::createObject("Example");
                std::string name = folder.filename().u8string();
                item.addMember("folder", choc::value::createString(name));
                item.addMember("copied", choc::value::createBool(!workspace.empty() && fs::is_directory(workspace / fs::u8path(name), ec)));
                auto list = choc::value::createEmptyArray();
                for (const auto& e : entries) {
                    auto entry = choc::value::createObject("Entry");
                    entry.addMember("file", choc::value::createString(e.filename().u8string()));
                    entry.addMember("description", choc::value::createString(leadingComment(e)));
                    list.addArrayElement(entry);
                }
                item.addMember("entries", list);
                items.addArrayElement(item);
            }
            o.addMember("items", items);
            return o;
        });

        // Copies an example to the workspace and answers the copy's folder. With "open", an earlier copy is used as it
        // is (the user's edits stay); with "new", a new copy is made next to it ("hello 2", "hello 3", ...). The
        // workspace gets the msi.d.ts of this version, which the copies' tsconfig.json refer to.
        wv.bind("kompou_copyExample", [](const ValueView& args) -> Value {
            std::string folder = argString(args, 0), mode = argString(args, 1);
            fs::path root = findExamplesFolder(), workspace = examplesWorkspace();
            fs::path from = root / fs::u8path(folder);
            std::error_code ec;
            // One folder of examples/, by its name: nothing above it or below it.
            if (root.empty() || folder.empty() || folder == "." || folder == ".." ||
                folder.find_first_of("/\\:") != std::string::npos || !fs::is_directory(from, ec))
                return error("There is no example " + folder + ".");
            if (workspace.empty()) return error("Kompou could not find your Documents folder to copy the example to.");
            try {
                fs::path to = workspace / fs::u8path(folder);
                if (mode == "new")
                    for (int n = 2; fs::exists(to, ec); ++n) to = workspace / fs::u8path(folder + " " + std::to_string(n));
                if (!fs::exists(to, ec)) {
                    copyExampleTree(from, to);
                    pointTsconfigAtWorkspace(to);
                }
                std::string dts(reinterpret_cast<const char*>(kompou_types_dts), size_t(kompou_types_dts_size));
                fs::path dtsPath = workspace / "msi.d.ts";
                std::string current;
                if (std::ifstream f(dtsPath, std::ios::binary); f) {
                    std::stringstream ss;
                    ss << f.rdbuf();
                    current = ss.str();
                }
                if (current != dts) std::ofstream(dtsPath, std::ios::binary | std::ios::trunc) << dts;
                auto o = choc::value::createObject("Copied");
                o.addMember("path", choc::value::createString(to.u8string()));
                return o;
            } catch (const std::exception& e) {
                return error("The example could not be copied to " + workspace.u8string() + ": " + e.what());
            }
        });

        // The practices (practice/Practices.h): Kompou's own and the user's, with the places searched and the user's
        // folder in Documents. The same list as `kompou practices --json`.
        wv.bind("kompou_practices", [](const ValueView&) -> Value {
            auto v = choc::json::parse(practice::toJson(practice::load()));
            v.addMember("userFolder", choc::value::createString(practice::userFolder()));
            auto added = choc::value::createEmptyArray();
            for (const auto& p : practice::addedPaths()) added.addArrayElement(choc::value::createString(p));
            v.addMember("added", added);
            return v;
        });

        // Adds a practice file or a folder of them to the user's paths (kept for kompou and kompou-gui alike), or
        // removes one: ("add" | "remove", path). Answers { error } when it cannot.
        wv.bind("kompou_practicePath", [](const ValueView& args) -> Value {
            std::string action = argString(args, 0), path = argString(args, 1);
            std::string message = action == "add" ? practice::addPath(path) : action == "remove" ? practice::removePath(path)
                                                                                                 : "unknown action " + action;
            if (!message.empty()) return error(message);
            return choc::value::createObject("Done");
        });

        // Opens "Kompou Practices" in the user's Documents folder, made first if it is not there.
        // The questions of a practice (practice/Generate.h): its parameters, with what each is for.
        wv.bind("kompou_practiceForm", [](const ValueView& args) -> Value {
            return choc::json::parse(practice::toJson(practice::readForm(argString(args, 0))));
        });

        // A new project from a practice: (practice file, { parameter: value }, location, "en" | "ja", project name). Makes the
        // project's folder in the location with installer.ts, the msi.d.ts of this version and a tsconfig.json, as
        // `kompou init --practice` does, and answers { path } of the installer.ts, or { errors: [...] } for what the answers lack.
        wv.bind("kompou_createFromPractice", [](const ValueView& args) -> Value {
            std::string file = argString(args, 0), location = argString(args, 2), lang = argString(args, 3);
            std::map<std::string, std::string> answers;
            if (args.isArray() && args.size() > 1 && args[1].isObject()) {
                // Held in a local: a member's name points into its view's own copy of the type, which a temporary
                // args[1] would free before the name is read.
                auto given = args[1];
                for (uint32_t i = 0; i < given.size(); ++i) {
                    auto m = given.getObjectMemberAt(i);
                    if (m.value.isString()) answers[m.name] = std::string(m.value.getString());
                }
            }
            auto g = practice::generate(file, answers, lang);
            if (!g.errors.empty()) return projectErrors(g.errors);
            return projectAnswer(project::createProject(location, argString(args, 4), g.installerTs));
        });

        // A new project with the example definition of `kompou init`: (target, or "" for all of them, location, project name). Answers as
        // kompou_createFromPractice, with the target to build first.
        wv.bind("kompou_createProject", [](const ValueView& args) -> Value {
            std::string name = argString(args, 0);
            auto target = pipeline::parseTarget(name);
            if (!name.empty() && !target) return projectErrors({"unknown package '" + name + "'"});
            auto o = projectAnswer(project::createProject(argString(args, 1), argString(args, 2), project::exampleInstaller(target), project::kExampleReadme));
            if (o.hasObjectMember("path"))
                o.addMember("target", choc::value::createString(pipeline::targetName(target ? *target : project::hostTarget())));
            return o;
        });

        wv.bind("kompou_openPracticesFolder", [](const ValueView&) -> Value {
            std::string folder = practice::userFolder();
            if (folder.empty()) return error("Kompou could not find your Documents folder.");
            std::error_code ec;
            fs::create_directories(fs::u8path(folder), ec);
            if (ec) return error("Kompou could not make " + folder + ": " + ec.message());
            shellOpen(folder);
            auto o = choc::value::createObject("Opened");
            o.addMember("path", choc::value::createString(folder));
            return o;
        });

        wv.bind("kompou_findEsbuild", [](const ValueView& args) -> Value {
            std::string entry = argString(args, 0), explicitPath = argString(args, 1);
            std::string dir = entry.empty() ? std::string() : fs::u8path(entry).parent_path().u8string();
            return choc::value::createString(frontend::findEsbuild(explicitPath, dir));
        });

        wv.bind("kompou_openExternal", [](const ValueView& args) -> Value {
            // Web pages only: the shell would run a program, or open a file, that it is given.
            std::string url = argString(args, 0);
            if (!startsWith(url, "https://")) return choc::value::createBool(false);
            shellOpen(url);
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
            std::string kind = argString(args, 1), initialDir = existingFolder(argString(args, 2));
            // The page's recent folders that still exist, each once, in its order.
            std::vector<std::string> places;
            if (args.isArray() && args.size() > 3 && args[3].isArray())
                for (uint32_t i = 0; i < args[3].size() && places.size() < 6; ++i) {
                    std::error_code ec;
                    if (!args[3][i].isString()) continue;
                    std::string p(args[3][i].getString());
                    if (fs::is_directory(fs::u8path(p), ec) && std::find(places.begin(), places.end(), p) == places.end())
                        places.push_back(p);
                }
            // Show the dialog after this call returns (no modal loop inside a WebView2 event).
            choc::messageloop::postMessage([this, id, kind, initialDir, places] {
                auto k = kind == "msi"        ? FileDialogKind::Package
                         : kind == "exe"      ? FileDialogKind::AnyFile
                         : kind == "practice" ? FileDialogKind::Practice
                         : kind == "folder"   ? FileDialogKind::Folder
                                              : FileDialogKind::Definition;
                auto path = showOpenDialog(window->getWindowHandle(), k, initialDir, places);
                JsonWriter w;
                w.beginObject().key("path");
                if (path) w.value(*path);
                else w.null();
                w.endObject();
                complete(id, true, w.take());
            });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_confirmDiscard", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            choc::messageloop::postMessage([this, id, question = argString(args, 1)] {
                bool discard = confirmDiscard(window->getWindowHandle(), question);
                JsonWriter w;
                w.beginObject().field("discard", discard).endObject();
                complete(id, true, w.take());
            });
            return choc::value::createBool(true);
        });

        wv.bind("kompou_build", [this](const ValueView& args) -> Value {
            int64_t id = argInt(args, 0);
            auto req = args.size() > 1 ? args[1] : ValueView();
            pipeline::BuildRequest r;
            r.target = pipeline::parseTarget(member(req, "target")).value_or(pipeline::Target::Msi);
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

void App::command(const std::string& name) { impl->event("command", jsonQuote(name)); }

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
    setWindowTheme(d.window->getWindowHandle(), systemUsesDarkTheme(), false);  // the page updates it
    d.window->setResizable(true);
    d.window->setMinimumSize(960, 600);
    d.window->centreWithSize(1360, 880);
    d.window->windowClosed = [] { choc::messageloop::stop(); };
    askBeforeClosing(d.window->getWindowHandle(), [&d] { return d.unsaved; });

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
