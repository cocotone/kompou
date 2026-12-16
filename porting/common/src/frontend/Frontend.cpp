// Replacement of src/frontend/Frontend.cpp for macOS / Linux.
// The root file with these differences, nothing else:
//   - findEsbuild: the same order as the root, with the names of esbuild on this OS (`esbuild`, and
//     node_modules/@esbuild/<os>-<arch>/bin/esbuild for the architectures this machine runs)
//   - KOMPOU0203: the hint names `esbuild`
//   - readText: UTF-16LE decoded as UTF-16 (wchar_t is 4 bytes here). A file that is neither UTF-16LE nor UTF-8 is an
//     error: the root reads it in the ANSI code page of Windows (REGEDIT4 files), which macOS and Linux do not have
//   - __kompou_host_env: getenv (the names are case-sensitive here, as the environment is)
//   - the temporary file of bundle: getpid and a steady clock instead of GetCurrentProcessId and GetTickCount64
#include "frontend/Frontend.h"

#include "core/Process.h"
#include "core/Text.h"

#include "js/QuickJS.h"

#include <algorithm>
#include <chrono>
#include <cstdint>
#include <cstdlib>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <vector>

#include <unistd.h>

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
    auto ticks = std::chrono::duration_cast<std::chrono::milliseconds>(std::chrono::steady_clock::now().time_since_epoch());
    auto out = fs::temp_directory_path() /
               ("kompou-bundle-" + std::to_string(getpid()) + "-" + std::to_string(ticks.count()) + ".js");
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
        std::error_code ec;
        fs::remove(out, ec);
        return false;
    }
    if (!r.output.empty()) fprintf(stderr, "%s", r.output.c_str());
    code = readFile(out);
    std::error_code ec;
    fs::remove(out, ec);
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
                "Put esbuild next to kompou or on PATH, set KOMPOU_ESBUILD,\n"
                "pass --esbuild <path>, or with Node.js run `npm install --save-dev esbuild` in your project.\n"
                "(Plain CommonJS .js files work without it.)");
        return false;
    }
    return bundle(esbuild, path, code, d, where);
}

void appendUtf8(char32_t c, std::string& out) {
    if (c < 0x80) {
        out += char(c);
    } else if (c < 0x800) {
        out += char(0xC0 | (c >> 6));
        out += char(0x80 | (c & 0x3F));
    } else if (c < 0x10000) {
        out += char(0xE0 | (c >> 12));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    } else {
        out += char(0xF0 | (c >> 18));
        out += char(0x80 | ((c >> 12) & 0x3F));
        out += char(0x80 | ((c >> 6) & 0x3F));
        out += char(0x80 | (c & 0x3F));
    }
}

/// UTF-16LE (after the BOM) as UTF-8. As the root's narrow (WideCharToMultiByte): an unpaired surrogate becomes U+FFFD;
/// an odd last byte is dropped.
std::string utf16leToUtf8(const std::string& bytes, size_t start) {
    std::string out;
    size_t n = (bytes.size() - start) / 2;
    auto unit = [&](size_t i) { return char16_t(uint8_t(bytes[start + 2 * i]) | (uint8_t(bytes[start + 2 * i + 1]) << 8)); };
    for (size_t i = 0; i < n; ++i) {
        char16_t u = unit(i);
        if (u >= 0xD800 && u <= 0xDBFF && i + 1 < n && unit(i + 1) >= 0xDC00 && unit(i + 1) <= 0xDFFF) {
            appendUtf8(0x10000 + ((char32_t(u) - 0xD800) << 10) + (char32_t(unit(i + 1)) - 0xDC00), out);
            ++i;
        } else if (u >= 0xD800 && u <= 0xDFFF) {
            appendUtf8(0xFFFD, out);
        } else {
            appendUtf8(u, out);
        }
    }
    return out;
}

/// Whether `bytes` is UTF-8 as MultiByteToWideChar(CP_UTF8, MB_ERR_INVALID_CHARS) accepts it: no overlong forms, no
/// surrogates, nothing above U+10FFFF.
bool isUtf8(const std::string& bytes) {
    size_t i = 0;
    const size_t n = bytes.size();
    while (i < n) {
        uint8_t b = uint8_t(bytes[i]);
        size_t len;
        char32_t c;
        if (b < 0x80) {
            ++i;
            continue;
        } else if (b >= 0xC2 && b <= 0xDF) {
            len = 2;
            c = b & 0x1F;
        } else if (b >= 0xE0 && b <= 0xEF) {
            len = 3;
            c = b & 0x0F;
        } else if (b >= 0xF0 && b <= 0xF4) {
            len = 4;
            c = b & 0x07;
        } else {
            return false;
        }
        if (n - i < len) return false;
        for (size_t k = 1; k < len; ++k) {
            uint8_t t = uint8_t(bytes[i + k]);
            if ((t & 0xC0) != 0x80) return false;
            c = (c << 6) | (t & 0x3F);
        }
        if ((len == 3 && (c < 0x800 || (c >= 0xD800 && c <= 0xDFFF))) || (len == 4 && (c < 0x10000 || c > 0x10FFFF)))
            return false;
        i += len;
    }
    return true;
}

// A text file for the definition's helpers (importRegFile): UTF-16LE with BOM (what regedit
// exports), UTF-8 (with or without BOM). The root reads anything else in the ANSI code page of Windows (REGEDIT4
// files); macOS and Linux have none, so that is an error here.
std::string readText(const fs::path& base, const std::string& rel) {
    auto p = (base / fs::u8path(rel)).lexically_normal();
    std::error_code ec;
    if (!fs::is_regular_file(p, ec)) throw choc::javascript::Error("file not found: " + p.u8string());
    std::string bytes = readFile(p);
    if (bytes.size() >= 2 && uint8_t(bytes[0]) == 0xFF && uint8_t(bytes[1]) == 0xFE) return utf16leToUtf8(bytes, 2);
    if (bytes.size() >= 3 && bytes.compare(0, 3, "\xEF\xBB\xBF") == 0) return bytes.substr(3);
    if (isUtf8(bytes)) return bytes;
    throw choc::javascript::Error(
        p.u8string() + " is neither UTF-16 (with a BOM) nor UTF-8. On Windows it would be read in the ANSI code page "
        "(REGEDIT4 files); macOS and Linux have none. Save the file as UTF-8, or export it again with regedit (UTF-16).");
}

// The files and folders below `rel`. With `separateLinks` (the macOS targets), symbolic links are listed on their own, under
// their own names, and are not among the files and folders: fs::relative resolves a link to what it points to, so that
// the link itself would be missing from the package with nothing said (importDirectory reports them, KOMPOU1711).
choc::value::Value listFiles(const fs::path& base, const std::string& rel, bool separateLinks) {
    auto root = (base / fs::u8path(rel)).lexically_normal();
    auto files = choc::value::createEmptyArray();
    auto dirs = choc::value::createEmptyArray();
    auto fileLinks = choc::value::createEmptyArray();
    auto dirLinks = choc::value::createEmptyArray();
    std::error_code ec;
    if (!fs::is_directory(root, ec))
        throw choc::javascript::Error("importDirectory(): folder not found: " + root.u8string());
    std::vector<std::string> f, dd, fl, dl;
    for (auto it = fs::recursive_directory_iterator(root, ec); it != fs::recursive_directory_iterator(); it.increment(ec)) {
        if (separateLinks && it->is_symlink(ec)) {
            // A link that points nowhere counts as a file.
            (it->is_directory(ec) ? dl : fl).push_back(it->path().lexically_relative(root).generic_u8string());
            continue;
        }
        auto r = fs::relative(it->path(), root, ec).generic_u8string();
        if (it->is_directory(ec)) dd.push_back(r);
        else if (it->is_regular_file(ec)) f.push_back(r);
    }
    std::sort(f.begin(), f.end());
    std::sort(dd.begin(), dd.end());
    std::sort(fl.begin(), fl.end());
    std::sort(dl.begin(), dl.end());
    for (auto& x : f) files.addArrayElement(x);
    for (auto& x : dd) dirs.addArrayElement(x);
    for (auto& x : fl) fileLinks.addArrayElement(x);
    for (auto& x : dl) dirLinks.addArrayElement(x);
    auto obj = choc::value::createObject("Listing");
    obj.addMember("files", files);
    obj.addMember("directories", dirs);
    obj.addMember("fileLinks", fileLinks);
    obj.addMember("directoryLinks", dirLinks);
    return obj;
}

} // namespace

std::string findEsbuild(const std::string& explicitPath, const std::string& entryDir) {
    std::error_code ec;
    if (!explicitPath.empty()) return explicitPath;
    if (const char* env = std::getenv("KOMPOU_ESBUILD"); env && *env) return env;
    // The esbuild packages of npm that run here: the native one first. An arm64 Mac also runs x64 (Rosetta).
#if defined(__APPLE__) && defined(__aarch64__)
    const char* rels[] = {"node_modules/@esbuild/darwin-arm64/bin/esbuild", "node_modules/@esbuild/darwin-x64/bin/esbuild"};
#elif defined(__APPLE__) && defined(__x86_64__)
    const char* rels[] = {"node_modules/@esbuild/darwin-x64/bin/esbuild"};
#elif defined(__linux__) && defined(__x86_64__)
    const char* rels[] = {"node_modules/@esbuild/linux-x64/bin/esbuild"};
#elif defined(__linux__) && defined(__aarch64__)
    const char* rels[] = {"node_modules/@esbuild/linux-arm64/bin/esbuild"};
#else
#error "porting: findEsbuild: the esbuild package of npm for this OS and CPU"
#endif
    auto searchUp = [&](const fs::path& start) -> std::string {
        if (start.empty()) return {};
        for (auto dir = fs::absolute(start, ec); !dir.empty(); dir = dir.parent_path()) {
            for (auto rel : rels)
                if (fs::is_regular_file(dir / rel, ec)) return (dir / rel).u8string();
            if (dir == dir.root_path()) break;
        }
        return {};
    };
    // The project's own esbuild (its version is pinned by its package-lock.json) comes first.
    if (auto found = searchUp(fs::u8path(entryDir)); !found.empty()) return found;
    const auto exeDir = fs::u8path(executableDir());
    // An esbuild shipped next to kompou / kompou-gui.
    if (!exeDir.empty() && fs::is_regular_file(exeDir / "esbuild", ec)) return (exeDir / "esbuild").u8string();
    if (auto found = searchUp(exeDir); !found.empty()) return found;
    return findOnPath("esbuild");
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
            // As GetEnvironmentVariableW: an unset or empty variable is undefined.
            const char* value = std::getenv(args.get<std::string>(0).c_str());
            if (!value || !*value) return {};
            return choc::value::createString(value);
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
        d.error("KOMPOU0202", entry.filename().u8string(), std::string("evaluating the definition failed: ") + e.what(),
                "Fix the error above. Only the \"kompou\" module is available at evaluation time (no Node.js APIs).");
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
