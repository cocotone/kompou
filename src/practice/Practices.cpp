#include "practice/Practices.h"

#include "core/JsonWriter.h"
#include "core/Process.h"
#include "core/Text.h"

#include <choc/text/choc_JSON.h>

#include <algorithm>
#include <filesystem>
#include <fstream>
#include <map>
#include <sstream>

namespace fs = std::filesystem;

namespace kompou::practice {

namespace {

constexpr const char* kFormat = "kompou-practice/1";

#if defined(_WIN32)
constexpr char kPathSeparator = ';';
#else
constexpr char kPathSeparator = ':';
#endif

std::string readFile(const fs::path& p, bool& ok) {
    std::ifstream f(p, std::ios::binary);
    ok = bool(f);
    std::stringstream ss;
    if (ok) ss << f.rdbuf();
    return ss.str();
}

/// The same path as Windows or the file system compares them: case-insensitive on Windows.
std::string pathKey(const fs::path& p) {
    std::string s = p.lexically_normal().u8string();
#if defined(_WIN32)
    s = toLowerAscii(s);
#endif
    while (s.size() > 1 && (s.back() == '/' || s.back() == '\\')) s.pop_back();
    return s;
}

std::string absolute(const std::string& path) {
    std::error_code ec;
    fs::path p = fs::absolute(fs::u8path(path), ec);
    if (ec) p = fs::u8path(path);
    return p.lexically_normal().u8string();
}

/// A string member of an object, else empty.
std::string text(const choc::value::ValueView& v, const char* name) {
    if (!v.isObject() || !v.hasObjectMember(name)) return {};
    auto m = v[name];
    return m.isString() ? std::string(m.getString()) : std::string();
}

/// The en and ja of a member that is { "en": ..., "ja": ... }.
void localized(const choc::value::ValueView& v, const char* name, std::string& en, std::string& ja) {
    if (!v.isObject() || !v.hasObjectMember(name)) return;
    en = text(v[name], "en");
    ja = text(v[name], "ja");
}

bool isPracticeFileName(const fs::path& p) {
    std::string name = toLowerAscii(p.filename().u8string());
    return endsWith(name, ".json") && !endsWith(name, ".schema.json") && !startsWith(name, ".");
}

/// Reads one file. A file that is not a practice of this version is a problem, not a practice.
void readPractice(const fs::path& file, Origin origin, Catalog& c) {
    bool ok = false;
    std::string content = readFile(file, ok);
    auto problem = [&](const std::string& message) { c.problems.push_back({file.u8string(), message}); };
    if (!ok) return problem("it cannot be read");
    choc::value::Value v;
    try {
        v = choc::json::parse(content);
    } catch (const choc::json::ParseError& e) {
        return problem(std::string("it is not JSON: ") + e.what() + " (line " + std::to_string(e.lineAndColumn.line) +
                       ", column " + std::to_string(e.lineAndColumn.column) + ")");
    } catch (const std::exception& e) {
        return problem(std::string("it is not JSON: ") + e.what());
    }
    if (!v.isObject()) return problem("it is not a JSON object");
    std::string format = text(v, "format");
    if (format.empty()) return problem(std::string("it has no \"format\": a practice starts with \"format\": \"") + kFormat + "\"");
    if (format != kFormat) {
        if (startsWith(format, "kompou-practice/"))
            return problem("it is written for another version of Kompou (" + format + "; this version reads " + kFormat + ")");
        return problem("its format is " + format + ", not " + kFormat);
    }
    Practice p;
    p.id = text(v, "id");
    p.path = file.u8string();
    p.origin = origin;
    std::string stem = file.stem().u8string();
    if (p.id.empty()) return problem("it has no \"id\"");
    if (p.id != stem) return problem("its id is " + p.id + " but its file name is " + stem + ".json: name the file after the id");
    localized(v, "title", p.titleEn, p.titleJa);
    if (p.titleEn.empty()) return problem("it has no title in English (\"title\": { \"en\": ... })");
    localized(v, "summary", p.summaryEn, p.summaryJa);
    p.checkedOn = text(v, "checkedOn");
    c.practices.push_back(std::move(p));
}

/// Reads a path: a practice file, or the practice files of a folder (sorted by name, not those of its subfolders).
void readPath(const std::string& path, Origin origin, Catalog& c, bool reportMissing) {
    fs::path p = fs::u8path(path);
    std::error_code ec;
    bool directory = fs::is_directory(p, ec);
    c.places.push_back({origin, path, directory || fs::is_regular_file(p, ec)});
    if (!c.places.back().exists) {
        if (reportMissing) c.problems.push_back({path, "there is no such file or folder"});
        return;
    }
    if (!directory) return readPractice(p, origin, c);
    std::vector<fs::path> files;
    for (auto it = fs::directory_iterator(p, fs::directory_options::skip_permission_denied, ec);
         it != fs::directory_iterator(); it.increment(ec)) {
        if (ec) break;
        if (it->is_regular_file(ec) && isPracticeFileName(it->path())) files.push_back(it->path());
    }
    if (ec) c.problems.push_back({path, "the folder cannot be read: " + ec.message()});
    std::sort(files.begin(), files.end());
    for (const auto& f : files) readPractice(f, origin, c);
}

std::vector<std::string> splitPathList(const std::string& list) {
    std::vector<std::string> out;
    size_t start = 0;
    while (start <= list.size()) {
        size_t end = list.find(kPathSeparator, start);
        if (end == std::string::npos) end = list.size();
        if (end > start) out.push_back(list.substr(start, end - start));
        start = end + 1;
    }
    return out;
}

void writeAddedPaths(const std::vector<std::string>& paths) {
    fs::path file = fs::u8path(addedPathsFile());
    if (file.empty()) throw std::runtime_error("Kompou could not find the folder for your settings");
    fs::create_directories(file.parent_path());
    JsonWriter w;
    w.beginObject().key("paths").beginArray();
    for (const auto& p : paths) w.value(p);
    w.endArray().endObject();
    std::ofstream f(file, std::ios::binary | std::ios::trunc);
    f << w.str() << "\n";
    if (!f) throw std::runtime_error("cannot write " + file.u8string());
}

} // namespace

const char* originName(Origin o) {
    switch (o) {
        case Origin::CommandLine: return "command line";
        case Origin::Environment: return "environment";
        case Origin::Added: return "added";
        case Origin::Documents: return "documents";
        case Origin::Vendor: return "vendor";
    }
    return "";
}

std::string vendorFolder() {
    auto isVendorFolder = [](const fs::path& dir) {
        std::error_code ec;
        return fs::is_regular_file(dir / "practice.schema.json", ec);
    };
    // KOMPOU_PRACTICES_DIRECTORY names it, even when it does not exist (load() reports that).
    if (std::string env = environmentVariable("KOMPOU_PRACTICES_DIRECTORY"); !env.empty()) return env;
    // The program is in <package>, <package>/bin, kompou-gui.app/Contents/MacOS, /usr/lib/kompou or a build folder
    // of the source tree (build/<preset>/src/gui/kompou-gui.app/Contents/MacOS is 7 folders below the source).
    fs::path dir = fs::u8path(executableDir());
    for (int up = 0; up < 8 && !dir.empty(); ++up) {
        for (const fs::path& c : {dir / "practices", dir / "Resources" / "practices", dir / "share" / "kompou" / "practices"})
            if (isVendorFolder(c)) return c.u8string();
        if (dir.parent_path() == dir) break;
        dir = dir.parent_path();
    }
    return {};
}

std::string userFolder() {
    std::string docs = ::kompou::documentsFolder();
    return docs.empty() ? std::string() : (fs::u8path(docs) / "Kompou Practices").u8string();
}

std::string addedPathsFile() {
    std::string settings = userSettingsFolder();
    return settings.empty() ? std::string() : (fs::u8path(settings) / "kompou" / "practices.json").u8string();
}

std::vector<std::string> addedPaths() {
    std::vector<std::string> out;
    std::string file = addedPathsFile();
    if (file.empty()) return out;
    bool ok = false;
    std::string content = readFile(fs::u8path(file), ok);
    if (!ok) return out;
    try {
        auto v = choc::json::parse(content);
        if (!v.isObject() || !v.hasObjectMember("paths") || !v["paths"].isArray()) return out;
        auto list = v["paths"];
        for (uint32_t i = 0; i < list.size(); ++i)
            if (list[i].isString() && !list[i].getString().empty()) out.emplace_back(list[i].getString());
    } catch (const std::exception&) {
        // A damaged file is as good as none; the next addPath writes a new one.
    }
    return out;
}

std::string addPath(const std::string& path) {
    if (path.empty()) return "no path was given";
    std::string full = absolute(path);
    std::error_code ec;
    fs::path p = fs::u8path(full);
    bool directory = fs::is_directory(p, ec);
    if (!directory && !fs::is_regular_file(p, ec)) return "there is no file or folder " + full;
    if (!directory && !isPracticeFileName(p)) return full + " is not a practice: a practice is a .json file";
    if (!directory) {
        Catalog c;
        readPractice(p, Origin::Added, c);
        if (!c.problems.empty()) return full + " is not a practice: " + c.problems.front().message;
    }
    auto paths = addedPaths();
    for (const auto& existing : paths)
        if (pathKey(fs::u8path(existing)) == pathKey(p)) return {};
    paths.push_back(full);
    try {
        writeAddedPaths(paths);
    } catch (const std::exception& e) {
        return std::string("the path could not be kept: ") + e.what();
    }
    return {};
}

std::string removePath(const std::string& path) {
    if (path.empty()) return "no path was given";
    auto paths = addedPaths();
    std::string key = pathKey(fs::u8path(absolute(path)));
    auto it = std::find_if(paths.begin(), paths.end(), [&](const std::string& p) {
        return pathKey(fs::u8path(p)) == key || p == path;
    });
    if (it == paths.end()) return path + " is not one of the added paths";
    paths.erase(it);
    try {
        writeAddedPaths(paths);
    } catch (const std::exception& e) {
        return std::string("the change could not be kept: ") + e.what();
    }
    return {};
}

Catalog load(const std::vector<std::string>& commandLine) {
    Catalog c;
    for (const auto& p : commandLine) readPath(absolute(p), Origin::CommandLine, c, true);
    for (const auto& p : splitPathList(environmentVariable("KOMPOU_PRACTICE_PATH"))) readPath(p, Origin::Environment, c, true);
    for (const auto& p : addedPaths()) readPath(p, Origin::Added, c, true);
    if (std::string user = userFolder(); !user.empty()) readPath(user, Origin::Documents, c, false);
    if (std::string vendor = vendorFolder(); !vendor.empty())
        readPath(vendor, Origin::Vendor, c, !environmentVariable("KOMPOU_PRACTICES_DIRECTORY").empty());
    else c.places.push_back({Origin::Vendor, {}, false});

    // The first practice of an id is used; the later ones are hidden by it. The same file reached twice (a folder
    // added and also in KOMPOU_PRACTICE_PATH) is listed once.
    std::map<std::string, std::string> first;  // id -> path
    std::vector<std::string> seen;
    std::vector<Practice> used, hidden;
    for (auto& p : c.practices) {
        std::string key = pathKey(fs::u8path(p.path));
        if (std::find(seen.begin(), seen.end(), key) != seen.end()) continue;
        seen.push_back(key);
        auto [it, inserted] = first.emplace(p.id, p.path);
        if (inserted) {
            used.push_back(std::move(p));
        } else {
            p.hiddenBy = it->second;
            hidden.push_back(std::move(p));
        }
    }
    std::stable_sort(used.begin(), used.end(), [](const Practice& a, const Practice& b) { return a.id < b.id; });
    c.practices = std::move(used);
    c.practices.insert(c.practices.end(), std::make_move_iterator(hidden.begin()), std::make_move_iterator(hidden.end()));
    return c;
}

std::string toJson(const Catalog& c) {
    JsonWriter w;
    w.beginObject();
    w.key("practices").beginArray();
    for (const auto& p : c.practices) {
        w.beginObject();
        w.field("id", p.id);
        w.key("title").beginObject().field("en", p.titleEn).field("ja", p.titleJa).endObject();
        w.key("summary").beginObject().field("en", p.summaryEn).field("ja", p.summaryJa).endObject();
        w.key("checkedOn").stringOrNull(p.checkedOn);
        w.field("path", p.path);
        w.field("origin", originName(p.origin));
        w.field("vendor", p.isVendor());
        w.key("hiddenBy").stringOrNull(p.hiddenBy);
        w.endObject();
    }
    w.endArray();
    w.key("problems").beginArray();
    for (const auto& p : c.problems) w.beginObject().field("path", p.path).field("message", p.message).endObject();
    w.endArray();
    w.key("places").beginArray();
    for (const auto& p : c.places)
        w.beginObject().field("origin", originName(p.origin)).key("path").stringOrNull(p.path).field("exists", p.exists).endObject();
    w.endArray();
    w.key("addedPathsFile").stringOrNull(addedPathsFile());
    w.endObject();
    return w.str();
}

} // namespace kompou::practice
