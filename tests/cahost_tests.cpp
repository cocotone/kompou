// Unit tests for the native parts of the custom action host that need no installer: the XML and
// JSON configuration file edits (cahost/ConfigEdit.cpp), their undo, and the checks of the files
// that an edit as LocalSystem may touch.
#include "../cahost/ConfigEdit.h"

#include <windows.h>

#include <cstdio>
#include <filesystem>
#include <fstream>
#include <sstream>
#include <string>

namespace fs = std::filesystem;
using namespace kompou::cahost;

namespace {

int g_failures = 0, g_checks = 0;

#define CHECK(cond)                                                                        \
    do {                                                                                   \
        ++g_checks;                                                                        \
        if (!(cond)) {                                                                     \
            ++g_failures;                                                                  \
            std::fprintf(stderr, "%s(%d): CHECK failed: %s\n", __FILE__, __LINE__, #cond); \
        }                                                                                  \
    } while (0)

#define CHECK_TEXT(file, expected)                                                                         \
    do {                                                                                                   \
        ++g_checks;                                                                                        \
        std::string actual_ = read(file);                                                                  \
        if (actual_ != (expected)) {                                                                       \
            ++g_failures;                                                                                  \
            std::fprintf(stderr, "%s(%d): unexpected text:\n--- got\n%s\n--- expected\n%s\n", __FILE__, __LINE__, \
                         actual_.c_str(), std::string(expected).c_str());                                \
        }                                                                                                  \
    } while (0)

fs::path g_dir;

std::wstring write(const char* name, const std::string& text) {
    auto p = g_dir / name;
    std::ofstream(p, std::ios::binary) << text;
    return p.wstring();
}

std::string read(const std::wstring& p) {
    std::ifstream f(p, std::ios::binary);
    std::ostringstream s;
    s << f.rdbuf();
    return s.str();
}

ConfigEdit edit(const char* format, const char* path, const char* action, const char* value = "", const char* type = "string") {
    ConfigEdit e;
    e.format = format;
    e.path = path;
    e.action = action;
    e.value = value;
    e.type = type;
    return e;
}

/// Applies the edit, checks the result, then undoes it and checks that the file is as before.
void roundTrip(const std::wstring& file, const ConfigEdit& e, const std::string& expected) {
    std::string before = read(file), error;
    ConfigOriginal o;
    CHECK(applyConfigEdit(file, e, &o, error));
    if (!error.empty()) std::fprintf(stderr, "  error: %s\n", error.c_str());
    CHECK_TEXT(file, expected);
    ConfigOriginal again;
    CHECK(ConfigOriginal::fromJson(o.toJson(), again));
    CHECK(restoreConfigEdit(file, e, again, error));
    if (!error.empty()) std::fprintf(stderr, "  error: %s\n", error.c_str());
    CHECK_TEXT(file, before);
}

void jsonTests() {
    const std::string base = "{\n    \"name\": \"app\",\n    \"port\": 80,\n    \"log\": {\n        \"level\": \"info\"\n    },\n"
                             "    \"hosts\": [\"a\", \"b\"]\n}\n";
    auto f = write("a.json", base);
    // Replace a value (the 4-space indentation and the order are kept).
    roundTrip(f, edit("json", "/port", "set", "8080", "number"),
              "{\n    \"name\": \"app\",\n    \"port\": 8080,\n    \"log\": {\n        \"level\": \"info\"\n    },\n"
              "    \"hosts\": [\"a\", \"b\"]\n}\n");
    // Add nested members (undo removes the outermost one it added).
    write("a.json", base);
    roundTrip(f, edit("json", "/db/connection/server", "set", "C:\\data"),
              "{\n    \"name\": \"app\",\n    \"port\": 80,\n    \"log\": {\n        \"level\": \"info\"\n    },\n"
              "    \"hosts\": [\"a\", \"b\"],\n    \"db\": {\n        \"connection\": {\n"
              "            \"server\": \"C:\\\\data\"\n        }\n    }\n}\n");
    // Remove a member, then put it back (a document on one line stays on one line).
    write("a.json", "{\"a\": 1, \"b\": {\"c\": true}}");
    std::string error;
    ConfigOriginal o;
    CHECK(applyConfigEdit(f, edit("json", "/b", "remove"), &o, error));
    CHECK_TEXT(f, "{\"a\": 1}");
    CHECK(o.existed);
    CHECK(restoreConfigEdit(f, edit("json", "/b", "remove"), o, error));
    CHECK_TEXT(f, "{\"a\": 1, \"b\": {\"c\": true}}");
    // A removed member goes back to its place.
    write("a.json", "{\n  \"a\": 1,\n  \"b\": 2,\n  \"c\": 3\n}\n");
    roundTrip(f, edit("json", "/b", "remove"), "{\n  \"a\": 1,\n  \"c\": 3\n}\n");
    roundTrip(f, edit("json", "/a", "remove"), "{\n  \"b\": 2,\n  \"c\": 3\n}\n");
    // Append to an array; booleans and raw JSON.
    write("a.json", "{\n  \"list\": [\n    1\n  ]\n}\n");
    CHECK(applyConfigEdit(f, edit("json", "/list/-", "set", "{\"x\": null}", "json"), &o, error));
    CHECK_TEXT(f, "{\n  \"list\": [\n    1,\n    {\"x\": null}\n  ]\n}\n");
    CHECK(o.created == "/list/1");
    CHECK(applyConfigEdit(f, edit("json", "/on", "set", "1", "boolean"), nullptr, error));
    CHECK(read(f).find("\"on\": true") != std::string::npos);
    // Errors: bad number, a member of a string, a missing file.
    CHECK(!applyConfigEdit(f, edit("json", "/n", "set", "abc", "number"), nullptr, error));
    write("a.json", "{\"s\": \"x\"}");
    CHECK(!applyConfigEdit(f, edit("json", "/s/t", "set", "1"), nullptr, error));
    CHECK(!applyConfigEdit((g_dir / "missing.json").wstring(), edit("json", "/a", "set", "1"), nullptr, error));
    // CRLF, a byte order mark and non-ASCII text survive.
    write("b.json", "\xEF\xBB\xBF{\r\n\t\"t\": \"\xE6\x97\xA5\"\r\n}\r\n");
    auto g = (g_dir / "b.json").wstring();
    roundTrip(g, edit("json", "/u", "set", "\xC3\xA9"), "\xEF\xBB\xBF{\r\n\t\"t\": \"\xE6\x97\xA5\",\r\n\t\"u\": \"\xC3\xA9\"\r\n}\r\n");
    // Nesting is limited, so that a file cannot exhaust the stack of the parser.
    auto deep = write("deep.json", "{\"a\": " + std::string(300, '[') + std::string(300, ']') + "}");
    CHECK(!applyConfigEdit(deep, edit("json", "/b", "set", "1"), nullptr, error));
    CHECK(error.find("nested deeper than 256") != std::string::npos);
    write("deep.json", "{\"a\": " + std::string(200, '[') + std::string(200, ']') + "}");
    CHECK(applyConfigEdit(deep, edit("json", "/b", "set", "1"), nullptr, error));
}

// checkFileForSystem: what a per-machine installation refuses to edit.
void systemFileTests() {
    std::wstring full;
    std::string error;
    auto refused = [&](const std::wstring& file, const char* why) {
        bool ok = !checkFileForSystem(file, full, error) && error.find(why) != std::string::npos;
        if (!ok) std::fprintf(stderr, "  %ls: expected \"%s\", got \"%s\"\n", file.c_str(), why, error.c_str());
        return ok;
    };
    CHECK(refused(L"\\\\server\\share\\app.config", "local drive"));
    CHECK(refused(L"\\\\?\\C:\\Windows\\win.ini", "local drive"));
    CHECK(refused((g_dir / "a.json").wstring() + L":stream", "local drive"));
    CHECK(refused((g_dir / "missing" / "a.json").wstring(), "does not exist"));
    CHECK(refused(g_dir.wstring(), "is a folder"));
    // A second name of the file.
    auto one = write("linked.json", "{}");
    auto two = (g_dir / "linked-too.json").wstring();
    CHECK(CreateHardLinkW(two.c_str(), one.c_str(), nullptr));
    CHECK(refused(one, "hard links"));
    // A junction on the path.
    fs::create_directories(g_dir / "target");
    write("target/t.json", "{}");
    std::wstring junction = (g_dir / "junction").wstring(), target = (g_dir / "target").wstring();
    std::wstring command = L"cmd /c mklink /J \"" + junction + L"\" \"" + target + L"\" >nul";
    CHECK(_wsystem(command.c_str()) == 0);
    CHECK(refused(junction + L"\\t.json", "link (junction or symbolic link)"));
    // A file of the tests' own folder: owned by the user who runs them, unless they run elevated.
    auto own = write("own.json", "{}");
    CHECK(checkFileForSystem(own, full, error) || error.find("is owned by") != std::string::npos);
    // A file of Windows passes, with its full path.
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    bool passed = checkFileForSystem(std::wstring(windows) + L"\\System32\\..\\win.ini", full, error);
    if (!passed) std::fprintf(stderr, "  win.ini: %s\n", error.c_str());
    CHECK(passed);
    CHECK(full == std::wstring(windows) + L"\\win.ini");
}

// ConfigFile: what was checked is what is edited. The file stays open, and the path no longer matters.
void openFileTests() {
    std::string error, text;
    auto handleOf = [](const std::wstring& path) {
        return CreateFileW(path.c_str(), GENERIC_READ, FILE_SHARE_READ | FILE_SHARE_WRITE | FILE_SHARE_DELETE, nullptr, OPEN_EXISTING, 0, nullptr);
    };
    // The state after a swap between the check and the opening: the open file is not the one the path was checked for.
    fs::create_directories(g_dir / "swapped");
    write("swapped/s.json", "{}");
    std::wstring junction = (g_dir / "swap").wstring(), target = (g_dir / "swapped").wstring();
    std::wstring command = L"cmd /c mklink /J \"" + junction + L"\" \"" + target + L"\" >nul";
    CHECK(_wsystem(command.c_str()) == 0);
    HANDLE h = handleOf(junction + L"\\s.json");
    CHECK(h != INVALID_HANDLE_VALUE);
    CHECK(!checkOpenFile(h, junction + L"\\s.json", error));
    CHECK(error.find("leads to another file") != std::string::npos);
    CloseHandle(h);
    // Another name of a file.
    auto one = write("open-one.json", "{}");
    CHECK(CreateHardLinkW((g_dir / "open-two.json").wstring().c_str(), one.c_str(), nullptr));
    h = handleOf(one);
    CHECK(!checkOpenFile(h, one, error));
    CHECK(error.find("hard links") != std::string::npos);
    CloseHandle(h);
    // A file of Windows passes, by its long path in any case.
    wchar_t windows[MAX_PATH];
    GetWindowsDirectoryW(windows, MAX_PATH);
    std::wstring ini = std::wstring(windows) + L"\\WIN.INI";
    h = handleOf(ini);
    bool passed = h != INVALID_HANDLE_VALUE && checkOpenFile(h, ini, error);
    if (!passed) std::fprintf(stderr, "  WIN.INI: %s\n", error.c_str());
    CHECK(passed);
    if (h != INVALID_HANDLE_VALUE) CloseHandle(h);

    // While it is open, nobody replaces, deletes or writes the file, or moves its folder away; reading goes on.
    fs::create_directories(g_dir / "held");
    auto file = write("held/h.json", "{\"a\": 1, \"long\": \"xxxxxxxxxxxxxxxxxxxxxxxxxxxxxxxx\"}");
    {
        ConfigFile f;
        CHECK(f.open(file, false, error));
        CHECK(!f.missing());
        CHECK(!MoveFileW(file.c_str(), (g_dir / "held" / "away.json").wstring().c_str()));
        CHECK(!MoveFileW((g_dir / "held").wstring().c_str(), (g_dir / "held-away").wstring().c_str()));
        CHECK(!DeleteFileW(file.c_str()));
        CHECK(!std::ofstream(file, std::ios::app).is_open());
        // Several edits through the one handle; the file gets shorter and longer.
        CHECK(applyConfigEdit(f, edit("json", "/long", "remove"), nullptr, error));
        CHECK(f.read(text, error) && text == "{\"a\": 1}");
        CHECK(applyConfigEdit(f, edit("json", "/b", "set", "2", "number"), nullptr, error));
        CHECK(f.read(text, error) && text == "{\"a\": 1, \"b\": 2}");
        CHECK(f.write("{}", error));
    }
    CHECK_TEXT(file, "{}");
    // A missing file is no refusal, and nothing makes it.
    ConfigFile none;
    CHECK(none.open((g_dir / "none.json").wstring(), false, error));
    CHECK(none.missing());
    CHECK(!none.read(text, error) && !none.write("x", error));
    CHECK(!fs::exists(g_dir / "none.json"));
    // A read-only file: an edit that changes nothing succeeds, another says why not.
    auto locked = write("locked.json", "{\"a\": 1}");
    SetFileAttributesW(locked.c_str(), FILE_ATTRIBUTE_READONLY);
    CHECK(applyConfigEdit(locked, edit("json", "/none", "remove"), nullptr, error));
    CHECK(!applyConfigEdit(locked, edit("json", "/a", "remove"), nullptr, error));
    CHECK(error.find("cannot write the file (error 5)") != std::string::npos);
    SetFileAttributesW(locked.c_str(), FILE_ATTRIBUTE_NORMAL);
    // As LocalSystem, a link or a second name is refused.
    CHECK(!ConfigFile().open(junction + L"\\s.json", true, error));
    CHECK(!ConfigFile().open(one, true, error));
    // The value of an edit may be a secret: the error, which goes to the log, does not repeat it.
    auto values = write("values.json", "{}");
    for (const char* type : {"number", "boolean", "json"}) {
        CHECK(!applyConfigEdit(values, edit("json", "/a", "set", "s3cret-value", type), nullptr, error));
        CHECK(!error.empty() && error.find("s3cret") == std::string::npos);
    }
}

void xmlTests() {
    const std::string base = "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<configuration>\r\n  <appSettings>\r\n"
                             "    <add key=\"Port\" value=\"80\" />\r\n  </appSettings>\r\n</configuration>\r\n";
    auto f = write("app.config", base);
    std::string error;
    // The declaration, its line break, "<a />" and the final line break are kept byte for byte.
    roundTrip(f, edit("xml", "/configuration/appSettings/add[@key='Port']/@value", "set", "9000"),
              "<?xml version=\"1.0\" encoding=\"utf-8\"?>\r\n<configuration>\r\n  <appSettings>\r\n"
              "    <add key=\"Port\" value=\"9000\" />\r\n  </appSettings>\r\n</configuration>\r\n");
    auto plain = write("plain.xml", "\xEF\xBB\xBF<a>\n  <b/>\n</a>");
    roundTrip(plain, edit("xml", "/a/b", "set", "x"), "\xEF\xBB\xBF<a>\n  <b>x</b>\n</a>");
    // An attribute of an existing element.
    ConfigOriginal o;
    CHECK(applyConfigEdit(f, edit("xml", "/configuration/appSettings/add[@key='Port']/@value", "set", "8080"), &o, error));
    CHECK(read(f).find("value=\"8080\"") != std::string::npos);
    CHECK(o.existed && o.value == "80");
    CHECK(restoreConfigEdit(f, edit("xml", "/configuration/appSettings/add[@key='Port']/@value", "set"), o, error));
    CHECK(read(f).find("value=\"80\"") != std::string::npos);
    // A new element with its attributes, indented like its siblings; undo removes it again.
    ConfigEdit add = edit("xml", "/configuration/appSettings/add[@key='Server']/@value", "set", "db.example.com");
    CHECK(applyConfigEdit(f, add, &o, error));
    if (!error.empty()) std::fprintf(stderr, "  error: %s\n", error.c_str());
    std::string t = read(f);
    CHECK(t.find("<add key=\"Server\" value=\"db.example.com\"") != std::string::npos);
    CHECK(t.find("\r\n    <add key=\"Server\"") != std::string::npos);
    CHECK(o.created == "/configuration/appSettings/add[@key='Server']");
    CHECK(restoreConfigEdit(f, add, o, error));
    CHECK(read(f).find("Server") == std::string::npos);
    // Element text, and a new parent element on the way.
    CHECK(applyConfigEdit(f, edit("xml", "/configuration/logging/level", "set", "debug"), &o, error));
    CHECK(read(f).find("<logging><level>debug</level></logging>") != std::string::npos);
    CHECK(o.created == "/configuration/logging");
    CHECK(restoreConfigEdit(f, edit("xml", "/configuration/logging/level", "set"), o, error));
    CHECK(read(f).find("logging") == std::string::npos);
    // Remove an element and put it back.
    ConfigEdit rm = edit("xml", "/configuration/appSettings/add[@key='Port']", "remove");
    CHECK(applyConfigEdit(f, rm, &o, error));
    CHECK(read(f).find("Port") == std::string::npos);
    CHECK(o.existed && o.parent == "/configuration/appSettings");
    CHECK(restoreConfigEdit(f, rm, o, error));
    CHECK(read(f).find("<add key=\"Port\" value=\"80\"") != std::string::npos);
    // Remove an attribute and put it back.
    ConfigEdit ra = edit("xml", "/configuration/appSettings/add/@value", "remove");
    CHECK(applyConfigEdit(f, ra, &o, error));
    CHECK(read(f).find("value=") == std::string::npos);
    CHECK(restoreConfigEdit(f, ra, o, error));
    CHECK(read(f).find("value=\"80\"") != std::string::npos);
    // Removing something that is not there changes nothing.
    CHECK(applyConfigEdit(f, edit("xml", "/configuration/nothing", "remove"), &o, error));
    CHECK(!o.existed);
    // Namespaces: a prefix for the XPath; new elements take the namespace of their parent.
    auto n = write("ns.xml", "<root xmlns=\"urn:x\"><a>1</a></root>");
    ConfigEdit ne = edit("xml", "/x:root/x:b", "set", "2");
    ne.namespaces = {{"x", "urn:x"}};
    CHECK(applyConfigEdit(n, ne, &o, error));
    if (!error.empty()) std::fprintf(stderr, "  error: %s\n", error.c_str());
    CHECK(read(n).find("<b>2</b>") != std::string::npos);
    if (read(n).find("<b>2</b>") == std::string::npos) std::fprintf(stderr, "  got: %s\n", read(n).c_str());
    // Errors: steps that cannot be created, a bad XPath, malformed XML.
    CHECK(!applyConfigEdit(f, edit("xml", "/configuration/a[2]", "set", "1"), nullptr, error));
    CHECK(!applyConfigEdit(f, edit("xml", "/configuration/[", "set", "1"), nullptr, error));
    auto bad = write("bad.xml", "<a><b></a>");
    CHECK(!applyConfigEdit(bad, edit("xml", "/a", "set", "1"), nullptr, error));
    CHECK(error.find("line") != std::string::npos);
}

// The owners a task and its folders may have before a per-machine installation registers its task there.
void ownerTests() {
    std::string who;
    CHECK(ownedByAdministrators(L"O:SYG:SYD:(A;;FA;;;SY)", who));
    CHECK(ownedByAdministrators(L"O:BA", who));
    CHECK(ownedByAdministrators(L"O:S-1-5-80-956008885-3418522649-1831038044-1853292631-2271478464", who));
    CHECK(!ownedByAdministrators(L"O:S-1-5-21-1-2-3-1001G:SYD:(A;;FA;;;SY)", who));
    CHECK(who == "S-1-5-21-1-2-3-1001");
    CHECK(!ownedByAdministrators(L"O:BU", who));
    CHECK(!ownedByAdministrators(L"O:LS", who));
    CHECK(!ownedByAdministrators(L"D:(A;;FA;;;SY)", who));  // no owner
    CHECK(!ownedByAdministrators(L"", who));
    CHECK(!ownedByAdministrators(L"not SDDL", who));
}

} // namespace

int main() {
    wchar_t tmp[MAX_PATH];
    GetTempPathW(MAX_PATH, tmp);
    g_dir = fs::path(tmp) / ("kompou-cahost-tests-" + std::to_string(GetCurrentProcessId()));
    fs::create_directories(g_dir);
    jsonTests();
    xmlTests();
    systemFileTests();
    openFileTests();
    ownerTests();
    std::error_code ec;
    fs::remove_all(g_dir, ec);
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
