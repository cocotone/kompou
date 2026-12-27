#include "frontend/Frontend.h"

#include "core/Paths.h"
#include "core/Process.h"
#include "core/Text.h"

#include "js/QuickJS.h"

#include <windows.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <filesystem>
#include <fstream>
#include <sstream>

extern const unsigned char kompou_runtime_js[];
extern const unsigned long long kompou_runtime_js_size;

namespace fs = std::filesystem;

namespace kompou::frontend {

namespace {

std::string readFile(const fs::path& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream ss;
    ss << f.rdbuf();
    return ss.str();
}

bool isScript(const std::string& ext) {
    return ext == ".ts" || ext == ".mts" || ext == ".cts" || ext == ".js" || ext == ".mjs" || ext == ".cjs";
}

/// Bundles `entry` into a single CommonJS script. "kompou" stays external and is
/// provided by the runtime at evaluation time.
bool bundle(const std::string& esbuild, const std::string& entry, std::string& code, Diagnostics& d,
            const std::string& where) {
    PrivateFolder work("bundle");
    auto out = work.path / "bundle.js";
    std::vector<std::string> args = {entry,
                                     "--bundle",
                                     "--format=cjs",
                                     "--platform=neutral",
                                     "--main-fields=module,main",
                                     "--target=es2020",
                                     "--external:kompou",
                                     "--charset=utf8",
                                     "--legal-comments=none",
                                     "--log-level=warning",
                                     "--outfile=" + out.u8string()};
    auto r = runProcess(esbuild, args);
    if (r.exitCode != 0) {
        d.error("KOMPOU0201", where, "esbuild could not compile " + entry + ":\n" + r.output,
                "Fix the TypeScript/JavaScript error shown above (file:line:column).");
        return false;
    }
    if (!r.output.empty()) fprintf(stderr, "%s", r.output.c_str());
    code = readFile(out);
    return true;
}

bool loadScript(const Options& opt, const std::string& path, std::string& code, Diagnostics& d, const std::string& where) {
    auto p = fs::u8path(path);
    auto ext = toLowerAscii(p.extension().u8string());
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) {
        d.error("KOMPOU0200", where, "file not found: " + path, "Check the path (relative paths start at installer.ts's folder).");
        return false;
    }
    auto esbuild = findEsbuild(opt.esbuildPath, p.parent_path().u8string());
    if (esbuild.empty()) {
        if (ext == ".js" || ext == ".cjs") {
            code = readFile(p);  // plain CommonJS / script, no bundling
            return true;
        }
        d.error("KOMPOU0203", where, "esbuild is required to compile " + p.filename().u8string(),
                "Put esbuild.exe next to kompou.exe (the release zip has it) or on PATH, set KOMPOU_ESBUILD,\n"
                "pass --esbuild <path>, or with Node.js run `npm install --save-dev esbuild` in your project.\n"
                "(Plain CommonJS .js files work without it.)");
        return false;
    }
    return bundle(esbuild, path, code, d, where);
}

// A text file for the definition's helpers (importRegFile): UTF-16LE with BOM (what regedit
// exports), UTF-8 (with or without BOM), otherwise the ANSI code page (REGEDIT4 files).
std::string readText(const fs::path& base, const std::string& rel) {
    auto p = (base / fs::u8path(rel)).lexically_normal();
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) throw choc::javascript::Error("file not found: " + p.u8string());
    std::string bytes = readFile(p);
    if (bytes.size() >= 2 && uint8_t(bytes[0]) == 0xFF && uint8_t(bytes[1]) == 0xFE) {
        std::wstring w((bytes.size() - 2) / 2, L'\0');
        std::memcpy(w.data(), bytes.data() + 2, w.size() * 2);
        return narrow(w);
    }
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) return bytes.substr(3);
    if (MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS, bytes.data(), int(bytes.size()), nullptr, 0) > 0 || bytes.empty())
        return bytes;
    int n = MultiByteToWideChar(CP_ACP, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    std::wstring w(size_t(n), L'\0');
    MultiByteToWideChar(CP_ACP, 0, bytes.data(), int(bytes.size()), w.data(), n);
    return narrow(w);
}

// The files and folders below `rel`. With `separateLinks` (the macOS targets), symbolic links are listed on their own, under
// their own names, and are not among the files and folders: fs::relative resolves a link to what it points to, so that
// the link itself would be missing from the package with nothing said.
choc::value::Value listFiles(const fs::path& base, const std::string& rel, bool separateLinks) {
    auto root = (base / fs::u8path(rel)).lexically_normal();
    auto files = choc::value::createEmptyArray();
    auto dirs = choc::value::createEmptyArray();
    auto links = choc::value::createEmptyArray();
    std::error_code ec;
    if (!fs::is_directory(root, ec))
        throw choc::javascript::Error("importDirectory(): folder not found: " + root.u8string());
    std::vector<std::string> f, dd, l;
    for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (separateLinks && it->is_symlink(ec)) {
            l.push_back(it->path().lexically_relative(root).generic_u8string());
            continue;
        }
        auto r = fs::relative(it->path(), root, ec).generic_u8string();
        if (it->is_directory(ec)) dd.push_back(r);
        else if (it->is_regular_file(ec)) f.push_back(r);
    }
    std::sort(f.begin(), f.end());
    std::sort(dd.begin(), dd.end());
    std::sort(l.begin(), l.end());
    for (auto& x : f) files.addArrayElement(x);
    for (auto& x : dd) dirs.addArrayElement(x);
    for (auto& x : l) links.addArrayElement(x);
    auto obj = choc::value::createObject("Listing");
    obj.addMember("files", files);
    obj.addMember("directories", dirs);
    obj.addMember("links", links);
    return obj;
}

} // namespace

std::string findEsbuild(const std::string& explicitPath, const std::string& entryDir) {
    std::error_code ec;
    if (!explicitPath.empty()) return explicitPath;
    if (const char* env = std::getenv("KOMPOU_ESBUILD"); env && *env) return env;
    const char* rels[] = {"node_modules/@esbuild/win32-x64/esbuild.exe", "node_modules/@esbuild/win32-arm64/esbuild.exe",
                          "node_modules/@esbuild/win32-ia32/esbuild.exe"};
    // Not above the project: what is there could be another user's, and esbuild runs with the rights of this one.
    auto searchUp = [&](const fs::path& start) -> std::string {
        for (const auto& dir : projectFolders(start))
            for (auto rel : rels)
                if (fs::is_regular_file(dir / rel, ec)) return (dir / rel).u8string();
        return {};
    };
    // The project's own esbuild (its version is pinned by its package-lock.json) comes first.
    if (auto found = searchUp(fs::u8path(entryDir)); !found.empty()) return found;
    const auto exeDir = fs::u8path(executableDir());
    // An esbuild.exe shipped next to kompou.exe / kompou-gui.exe (scripts/build-cli.bat, scripts/build-gui.bat).
    if (!exeDir.empty() && fs::is_regular_file(exeDir / "esbuild.exe", ec)) return (exeDir / "esbuild.exe").u8string();
    if (auto found = searchUp(exeDir); !found.empty()) return found;
    return findOnPath("esbuild.exe");
}

bool evaluateDefinition(const Options& opt, std::string& json, Diagnostics& d) {
    auto entry = fs::u8path(opt.entry);
    auto ext = toLowerAscii(entry.extension().u8string());
    std::error_code ec;
    if (!fs::is_regular_file(entry, ec)) {
        d.error("KOMPOU0200", "", "definition not found: " + opt.entry,
                "Pass the path of installer.ts (or run `kompou build` in its folder).");
        return false;
    }
    if (ext == ".json") {
        json = readFile(entry);
        return true;
    }
    if (!isScript(ext)) {
        d.error("KOMPOU0204", "", "unsupported definition file type '" + ext + "'", "Use .ts, .js or .json.");
        return false;
    }
    std::string code;
    if (!loadScript(opt, opt.entry, code, d, entry.filename().u8string())) return false;

    auto base = fs::absolute(entry, ec).parent_path();
    try {
        auto ctx = kompou::js::createContext();
        ctx.registerFunction("__kompou_host_listFiles", [base, separateLinks = opt.target != "msi"](choc::javascript::ArgumentList args) -> choc::value::Value {
            return listFiles(base, args.get<std::string>(0), separateLinks);
        });
        ctx.registerFunction("__kompou_host_readText", [base](choc::javascript::ArgumentList args) -> choc::value::Value {
            return choc::value::createString(readText(base, args.get<std::string>(0)));
        });
        ctx.registerFunction("__kompou_host_env", [](choc::javascript::ArgumentList args) -> choc::value::Value {
            auto name = widen(args.get<std::string>(0));
            DWORD n = GetEnvironmentVariableW(name.c_str(), nullptr, 0);
            if (n == 0) return {};
            std::wstring buf(n, L'\0');
            n = GetEnvironmentVariableW(name.c_str(), buf.data(), n);
            buf.resize(n);
            return choc::value::createString(narrow(buf));
        });
        ctx.registerFunction("__kompou_host_version", [](choc::javascript::ArgumentList) -> choc::value::Value {
            return choc::value::createString(KOMPOU_VERSION);
        });
        ctx.registerFunction("__kompou_host_target", [target = opt.target](choc::javascript::ArgumentList) -> choc::value::Value {
            return choc::value::createString(target);
        });
        ctx.registerFunction("__kompou_host_warn", [&d](choc::javascript::ArgumentList args) -> choc::value::Value {
            d.warning(args.get<std::string>(0), args.get<std::string>(1), args.get<std::string>(2), args.get<std::string>(3));
            return {};
        });
        ctx.registerFunction("__kompou_host_error", [&d](choc::javascript::ArgumentList args) -> choc::value::Value {
            d.error(args.get<std::string>(0), args.get<std::string>(1), args.get<std::string>(2), args.get<std::string>(3));
            return {};
        });
        ctx.registerFunction("__kompou_host_log", [](choc::javascript::ArgumentList args) -> choc::value::Value {
            fprintf(stderr, "%s\n", args.get<std::string>(0).c_str());
            return {};
        });
        ctx.evaluateExpression(
            "globalThis.console = { log: (...a) => __kompou_host_log(a.map(String).join(' ')),"
            " warn: (...a) => __kompou_host_log('warning: ' + a.map(String).join(' ')),"
            " error: (...a) => __kompou_host_log('error: ' + a.map(String).join(' ')) };");
        ctx.evaluateExpression(std::string(reinterpret_cast<const char*>(kompou_runtime_js), size_t(kompou_runtime_js_size)));
        std::string wrapped = "(function () { var module = { exports: {} };\n"
                              "(function (module, exports, require) {\n" +
                              code +
                              "\n})(module, module.exports, __kompou_require);\n"
                              "return __kompou_finish(module.exports); })()";
        auto result = ctx.evaluateExpression(wrapped);
        if (!result.isString()) {
            d.error("KOMPOU0205", entry.filename().u8string(), "the definition did not evaluate to an object",
                    "End installer.ts with `export default defineProduct({ ... })`.");
            return false;
        }
        json = std::string(result.getString());
    } catch (const choc::javascript::Error& e) {
        // A folder or a file that the definition reads and that is not there (listFiles, readText): often the output of a
        // build that has not run yet.
        const std::string what = e.what();
        const bool missing = what.find("importDirectory(): folder not found: ") != std::string::npos || what.find("file not found: ") != std::string::npos;
        d.error("KOMPOU0202", entry.filename().u8string(), "evaluating the definition failed: " + what,
                missing ? "Check the path: it is relative to the folder of " + entry.filename().u8string() +
                              ". If your build makes the files, run that build first."
                        : "Fix the error above. Only the \"kompou\" module is available at evaluation time (no Node.js APIs).");
        return false;
    }
    return true;
}

bool bundleCustomActions(ir::Package& pkg, const Options& opt, Diagnostics& d) {
    bool ok = true;
    for (auto& ca : pkg.customActions) {
        if (!ca.bundledCode.empty() || ca.scriptPath.empty()) continue;
        std::string code;
        if (!loadScript(opt, ca.scriptPath, code, d, ca.where + ".script")) {
            ok = false;
            continue;
        }
        ca.bundledCode = std::move(code);
    }
    return ok;
}

} // namespace kompou::frontend
