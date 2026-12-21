// Tests of a backend (porting/common/<backend>): msi.h /
// msiquery.h, fci.h / fdi.h and the code page conversion, first through the root's code that uses them (buildMsi,
// readSnapshot, buildCabinet, extractFromCabinet), then through the API itself within what the root uses.
//
// The expectations are what msi.dll and cabinet.dll do, except where a test says otherwise.
//
//   kompou_backend_tests <work dir>
#include "core/Diagnostics.h"
#include "core/Text.h"
#include "ir/FromJson.h"
#include "msi/Build.h"
#include "msi/Cabinet.h"
#include "msi/Dump.h"
#include "msi/Lower.h"

#include <windows.h>
#include <msiquery.h>

#include <algorithm>
#include <cstdio>
#include <filesystem>
#include <fstream>
#include <iterator>
#include <map>
#include <string>
#include <utility>
#include <vector>

namespace fs = std::filesystem;
using namespace kompou;

// The code page corrections of this build (winapi/CMakeLists.txt; (code page << 16) | code point).
extern "C" {
extern const unsigned winapi_codepage_corrections[];
extern const size_t winapi_codepage_correction_count;
}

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

#define CHECK_EQ(a, b)                                                                                \
    do {                                                                                              \
        ++g_checks;                                                                                   \
        auto va = (a);                                                                                \
        auto vb = (b);                                                                                \
        if (!(va == vb)) {                                                                            \
            ++g_failures;                                                                             \
            std::fprintf(stderr, "%s(%d): CHECK_EQ failed: %s == %s\n", __FILE__, __LINE__, #a, #b); \
        }                                                                                             \
    } while (0)

fs::path g_work;

std::string readFile(const fs::path& p) {
    std::ifstream in(p, std::ios::binary);
    return std::string(std::istreambuf_iterator<char>(in), std::istreambuf_iterator<char>());
}

void writeFile(const fs::path& p, const std::string& data) {
    std::ofstream out(p, std::ios::binary);
    out << data;
}

/// A directory of its own under the work directory, emptied first.
fs::path workDir(const std::string& name) {
    auto dir = g_work / name;
    std::error_code ec;
    fs::remove_all(dir, ec);
    fs::create_directories(dir);
    return dir;
}

void printDiagnostics(const Diagnostics& diags) {
    for (auto& d : diags.items) std::fprintf(stderr, "  %s\n", formatDiagnostic(d).c_str());
}

// ---- small MSI helpers -----------------------------------------------------------------------------------------------

struct Handle {
    MSIHANDLE h = 0;
    Handle() = default;
    explicit Handle(MSIHANDLE v) : h(v) {}
    ~Handle() { MsiCloseHandle(h); }
    Handle(const Handle&) = delete;
    Handle& operator=(const Handle&) = delete;
    MSIHANDLE* put() {
        MsiCloseHandle(h);
        h = 0;
        return &h;
    }
};

std::string recordString(MSIHANDLE rec, UINT field) {
    DWORD len = 0;
    if (MsiRecordGetStringW(rec, field, nullptr, &len) != ERROR_SUCCESS) return "<error>";
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    if (MsiRecordGetStringW(rec, field, buf.data(), &len) != ERROR_SUCCESS) return "<error>";
    buf.resize(len);
    return narrow(buf);
}

std::string recordStream(MSIHANDLE rec, UINT field) {
    std::string out;
    char buf[1000];
    for (;;) {
        DWORD n = sizeof buf;
        if (MsiRecordReadStream(rec, field, buf, &n) != ERROR_SUCCESS) return "<error>";
        if (n == 0) return out;
        out.append(buf, n);
    }
}

// Summary information property ids (the root uses the numbers, so the compatibility layer has no PID_ names).
constexpr UINT kPidTitle = 2, kPidSubject = 3, kPidTemplate = 7, kPidCreateDtm = 12, kPidPageCount = 14,
               kPidWordCount = 15;

std::string lastError() {
    Handle rec(MsiGetLastErrorRecord());
    if (!rec.h) return {};
    DWORD len = 0;
    WCHAR empty[1] = {};
    MsiFormatRecordW(0, rec.h, empty, &len);
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiFormatRecordW(0, rec.h, buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

UINT exec(MSIHANDLE db, const std::wstring& sql) {
    Handle view;
    UINT rc = MsiDatabaseOpenViewW(db, sql.c_str(), view.put());
    if (rc == ERROR_SUCCESS) rc = MsiViewExecute(view.h, 0);
    if (rc != ERROR_SUCCESS) std::fprintf(stderr, "  %s: %u %s\n", narrow(sql).c_str(), rc, lastError().c_str());
    return rc;
}

/// The number of fields of a record (0 for no record: MsiRecordGetFieldCount gives (UINT)-1 then, as on Windows).
UINT fieldCount(MSIHANDLE rec) { return rec ? MsiRecordGetFieldCount(rec) : 0; }

/// The rows of a query, each as the text of its fields ("<null>" for null fields, "<stream:...>" for streams).
std::vector<std::vector<std::string>> query(MSIHANDLE db, const std::wstring& sql, bool streams = false) {
    std::vector<std::vector<std::string>> rows;
    Handle view;
    if (MsiDatabaseOpenViewW(db, sql.c_str(), view.put()) != ERROR_SUCCESS) return {{"<open failed>"}};
    if (MsiViewExecute(view.h, 0) != ERROR_SUCCESS) return {{"<execute failed>"}};
    Handle types;
    MsiViewGetColumnInfo(view.h, MSICOLINFO_TYPES, types.put());
    for (;;) {
        Handle rec;
        UINT rc = MsiViewFetch(view.h, rec.put());
        if (rc == ERROR_NO_MORE_ITEMS) break;
        if (rc != ERROR_SUCCESS) return {{"<fetch failed>"}};
        std::vector<std::string> row;
        for (UINT i = 1; i <= fieldCount(rec.h); ++i) {
            bool binary = recordString(types.h, i)[0] == 'v' || recordString(types.h, i)[0] == 'V';
            if (MsiRecordIsNull(rec.h, i)) row.push_back("<null>");
            else if (binary) row.push_back(streams ? "<stream:" + recordStream(rec.h, i) + ">" : "<stream>");
            else row.push_back(recordString(rec.h, i));
        }
        rows.push_back(std::move(row));
    }
    return rows;
}

// ---- the root's code -------------------------------------------------------------------------------------------------

const char* kDefinition = R"({
  "product": { "name": "Backend テスト", "manufacturer": "Kompou tests", "version": "1.2.3", "codepage": 932,
               "upgradeCode": "{2FA96AF0-60F3-47A9-9B86-62996CE2215B}" },
  "directories": { "INSTALLFOLDER": { "parent": "ProgramFiles64Folder", "name": "Backend Test" } },
  "features": { "Main": { "title": "Main" } },
  "components": {
    "App": { "directory": "INSTALLFOLDER", "feature": "Main", "file": "hello.txt" },
    "Reg": { "directory": "INSTALLFOLDER", "feature": "Main",
             "registry": [{ "key": "Software\\Kompou tests", "name": "x", "value": "1", "keyPath": true }] }
  }
})";

// buildMsi (lower -> buildCabinet -> writeDatabase) and readSnapshot: every table and row lower() makes is in the
// package, the cabinet is embedded and holds the file.
void test_build_and_read_back() {
    auto dir = workDir("build");
    Diagnostics diags;
    ir::Package pkg;
    CHECK(ir::packageFromJson(kDefinition, KOMPOU_TEST_FIXTURES, pkg, diags));

    msi::BuildOptions opt;
    opt.outputPath = (dir / "backend.msi").u8string();
    bool built = msi::buildMsi(pkg, opt, diags);
    printDiagnostics(diags);
    CHECK(built);
    if (!built) return;

    // What lower() makes (the GUIDs of the package code aside, as buildMsi does it).
    msi::LowerOptions lo;
    lo.workDir = workDir("lower").u8string();
    msi::LowerResult expected;
    Diagnostics lowerDiags;
    CHECK(msi::lower(pkg, lo, expected, lowerDiags));

    msi::DumpOptions dopt;
    dopt.includeValidation = true;
    dopt.includeVolatile = true;
    auto snap = msi::readSnapshot(opt.outputPath, dopt);
    for (auto& [name, table] : expected.db.tables) {
        auto* t = snap.table(name);
        CHECK(t != nullptr);
        if (!t) {
            std::fprintf(stderr, "  missing table %s\n", name.c_str());
            continue;
        }
        CHECK_EQ(t->rows.size(), table.rows.size());
        CHECK_EQ(t->columns.size(), table.def.columns.size());
        for (size_t i = 0; i < t->columns.size() && i < table.def.columns.size(); ++i) {
            CHECK_EQ(t->columns[i], table.def.columns[i].name);
            CHECK_EQ(t->types[i], table.def.columns[i].idtType());
            CHECK_EQ(bool(t->isKey[i]), table.def.columns[i].primaryKey);
        }
    }
    CHECK_EQ(snap.property("ProductName"), std::string("Backend テスト"));
    CHECK_EQ(snap.property("ProductVersion"), std::string("1.2.3"));
    CHECK_EQ(snap.property("Manufacturer"), std::string("Kompou tests"));
    auto* component = snap.table("Component");
    CHECK(component && component->get("App", "KeyPath") == "App");
    CHECK(component && component->get("App", "Directory_") == "INSTALLFOLDER");
    auto* validation = snap.table("_Validation");
    CHECK(validation && validation->get("File/File", "Category") == "Identifier");
    CHECK(validation && validation->get("File/Component_", "KeyTable") == "Component");
    CHECK(validation && validation->get("Component/KeyPath", "Nullable") == "Y");

    std::map<std::string, std::string> summary(snap.summary.begin(), snap.summary.end());
    CHECK_EQ(summary["Title"], std::string("\"Installation Database\""));
    CHECK_EQ(summary["Subject"], std::string("\"Backend テスト\""));
    CHECK_EQ(summary["Template"], std::string("\"x64;1033\""));
    CHECK(summary["PackageCode"].size() == 40);  // "{GUID}" in quotes
    CHECK(summary.count("CreateTime") == 1);
    CHECK_EQ(summary["WordCount"], std::string("2"));

    auto json = msi::snapshotJson(snap);
    CHECK(json.find("\"Backend テスト\"") != std::string::npos);

    // The embedded cabinet: Media.Cabinet names a _Streams row, which FDI reads.
    auto* media = snap.table("Media");
    CHECK(media && media->rows.size() == 1);
    if (!media || media->rows.empty()) return;
    std::string cabinet = media->get(media->rows.begin()->first, "Cabinet");
    CHECK(cabinet.size() > 1 && cabinet[0] == '#');
    Handle db;
    CHECK_EQ(MsiOpenDatabaseW(widen(opt.outputPath).c_str(), MSIDBOPEN_READONLY, db.put()), UINT(ERROR_SUCCESS));
    auto streams = query(db.h, L"SELECT `Name`, `Data` FROM `_Streams`", true);
    std::string cabData;
    for (auto& row : streams)
        if (row.size() == 2 && row[0] == cabinet.substr(1)) cabData = row[1].substr(8, row[1].size() - 9);
    CHECK(cabData.substr(0, 4) == "MSCF");
    auto cabPath = dir / "embedded.cab";
    writeFile(cabPath, cabData);
    auto* file = snap.table("File");
    CHECK(file && file->rows.size() == 1);
    if (!file || file->rows.empty()) return;
    auto out = dir / "hello.out";
    CHECK(msi::extractFromCabinet(cabPath.u8string(), file->rows.begin()->first, out.u8string()));
    CHECK_EQ(readFile(out), readFile(fs::path(KOMPOU_TEST_FIXTURES) / "hello.txt"));
}

// buildCabinet and extractFromCabinet with the compressions the backend writes, several files and folders.
void test_cabinets() {
    auto dir = workDir("cab");
    std::vector<msi::CabEntry> entries;
    std::string big;
    for (int i = 0; i < 200000; ++i) big += char('a' + (i * 7919) % 26);
    std::map<std::string, std::string> contents = {
        {"empty.txt", ""}, {"small.txt", "hello\n"}, {"big.bin", big}, {"日本語.txt", "名前は UTF-8\n"}};
    for (auto& [name, data] : contents) {
        auto p = dir / fs::u8path(name);
        writeFile(p, data);
        entries.push_back({p.u8string(), name, data.size()});
    }
    for (const char* compression : {"none", "mszip"}) {
        auto cab = dir / (std::string(compression) + ".cab");
        try {
            msi::buildCabinet(cab.u8string(), entries, compression);
        } catch (const FatalError& e) {
            std::fprintf(stderr, "  %s: %s\n", compression, e.diag.message.c_str());
            CHECK(false);
            continue;
        }
        CHECK(fs::exists(cab));
        std::map<std::string, std::string> wanted;
        for (auto& [name, data] : contents) wanted[name] = (dir / fs::u8path(std::string(compression) + "-" + name)).u8string();
        CHECK_EQ(msi::extractFromCabinet(cab.u8string(), wanted), contents.size());
        for (auto& [name, data] : contents) CHECK_EQ(readFile(fs::u8path(wanted[name])), data);
        CHECK(!msi::extractFromCabinet(cab.u8string(), "absent.txt", (dir / "absent.out").u8string()));
    }
    // Not a cabinet: FDICopy fails, and nothing is extracted.
    writeFile(dir / "not.cab", "not a cabinet");
    CHECK(!msi::extractFromCabinet((dir / "not.cab").u8string(), "small.txt", (dir / "x.out").u8string()));
    CHECK(!fs::exists(dir / "x.out"));
}

// ---- the API itself --------------------------------------------------------------------------------------------------

void test_raw_database() {
    auto dir = workDir("raw");
    auto path = widen((dir / "raw.msi").u8string());
    auto blob = dir / "blob.bin";
    writeFile(blob, std::string("\x00\x01\x02stream", 9));
    {
        Handle db;
        CHECK_EQ(MsiOpenDatabaseW(path.c_str(), MSIDBOPEN_CREATE, db.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(exec(db.h, L"CREATE TABLE `Things` (`Name` CHAR(72) NOT NULL, `Count` SHORT, `Size` LONG NOT NULL, "
                            L"`Text` LONGCHAR LOCALIZABLE, `Data` OBJECT PRIMARY KEY `Name`)"),
                 UINT(ERROR_SUCCESS));
        CHECK_EQ(exec(db.h, L"CREATE TABLE `Pairs` (`A` CHAR(10) NOT NULL, `B` INT NOT NULL PRIMARY KEY `A`, `B`)"),
                 UINT(ERROR_SUCCESS));

        Handle view;
        CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELECT * FROM `Things`", view.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiViewExecute(view.h, 0), UINT(ERROR_SUCCESS));
        Handle rec(MsiCreateRecord(5));
        MsiRecordSetStringW(rec.h, 1, L"one");
        MsiRecordSetInteger(rec.h, 2, 7);
        MsiRecordSetInteger(rec.h, 3, 100000);
        // ASCII: the database has the neutral code page 0, which Windows Installer converts with the ANSI code page;
        // the root always sets one (test_codepage_database).
        MsiRecordSetStringW(rec.h, 4, L"plain text");
        CHECK_EQ(MsiRecordSetStreamW(rec.h, 5, widen(blob.u8string()).c_str()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiViewModify(view.h, MSIMODIFY_INSERT, rec.h), UINT(ERROR_SUCCESS));
        Handle rec2(MsiCreateRecord(5));
        MsiRecordSetStringW(rec2.h, 1, L"two");
        MsiRecordSetInteger(rec2.h, 3, -5);
        MsiRecordSetStringW(rec2.h, 4, L"");  // an empty string is null
        CHECK_EQ(MsiViewModify(view.h, MSIMODIFY_INSERT, rec2.h), UINT(ERROR_SUCCESS));
        // A duplicate key.
        CHECK_EQ(MsiViewModify(view.h, MSIMODIFY_INSERT, rec2.h), UINT(ERROR_FUNCTION_FAILED));
        CHECK(!lastError().empty());
        // NOT NULL.
        Handle rec3(MsiCreateRecord(5));
        MsiRecordSetStringW(rec3.h, 1, L"three");
        CHECK_EQ(MsiViewModify(view.h, MSIMODIFY_INSERT, rec3.h), UINT(ERROR_FUNCTION_FAILED));

        Handle pairs;
        CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELECT `A`, `B` FROM `Pairs`", pairs.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiViewExecute(pairs.h, 0), UINT(ERROR_SUCCESS));
        for (auto [a, b] : {std::pair{L"x", 2}, std::pair{L"x", 1}, std::pair{L"a", 3}}) {
            Handle r(MsiCreateRecord(2));
            MsiRecordSetStringW(r.h, 1, a);
            MsiRecordSetInteger(r.h, 2, b);
            CHECK_EQ(MsiViewModify(pairs.h, MSIMODIFY_INSERT, r.h), UINT(ERROR_SUCCESS));
        }

        // Errors of the SQL and of the tables.
        Handle bad;
        CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELEKT * FROM `Things`", bad.put()), UINT(ERROR_BAD_QUERY_SYNTAX));
        CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELECT * FROM `Nothing`", bad.put()), UINT(ERROR_BAD_QUERY_SYNTAX));
        CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELECT `Nope` FROM `Things`", bad.put()), UINT(ERROR_BAD_QUERY_SYNTAX));

        // Summary information of a new database.
        Handle sum;
        CHECK_EQ(MsiGetSummaryInformationW(db.h, nullptr, 20, sum.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidTitle, VT_LPSTR, 0, nullptr, L"Raw タイトル"), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidTemplate, VT_LPSTR, 0, nullptr, L"x64;1033"), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidPageCount, VT_I4, 500, nullptr, nullptr), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidWordCount, VT_I4, 2, nullptr, nullptr), UINT(ERROR_SUCCESS));
        FILETIME ft{0x12345678u, 0x01D00000u};
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidCreateDtm, VT_FILETIME, 0, &ft, nullptr), UINT(ERROR_SUCCESS));
        // A type that does not fit the property.
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidTitle, VT_I4, 1, nullptr, nullptr), UINT(ERROR_DATATYPE_MISMATCH));
        CHECK_EQ(MsiSummaryInfoPersist(sum.h), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiDatabaseCommit(db.h), UINT(ERROR_SUCCESS));
    }

    Handle db;
    CHECK_EQ(MsiOpenDatabaseW(path.c_str(), MSIDBOPEN_READONLY, db.put()), UINT(ERROR_SUCCESS));
    auto things = query(db.h, L"SELECT * FROM `Things`", true);
    CHECK_EQ(things.size(), size_t(2));
    if (things.size() == 2) {
        // Rows come in primary key order.
        CHECK((things[0] == std::vector<std::string>{"one", "7", "100000", "plain text", std::string("<stream:\x00\x01\x02stream>", 18)}));
        CHECK((things[1] == std::vector<std::string>{"two", "<null>", "-5", "<null>", "<null>"}));
    }
    // A composite key; the order of the rows follows the stored key values (string ids for strings), which the root
    // does not depend on (Dump.cpp sorts).
    auto pairs = query(db.h, L"SELECT `B`, `A` FROM `Pairs`");
    std::sort(pairs.begin(), pairs.end());
    CHECK((pairs == std::vector<std::vector<std::string>>{{"1", "x"}, {"2", "x"}, {"3", "a"}}));

    Handle view;
    CHECK_EQ(MsiDatabaseOpenViewW(db.h, L"SELECT * FROM `Things`", view.put()), UINT(ERROR_SUCCESS));
    Handle names, types;
    CHECK_EQ(MsiViewGetColumnInfo(view.h, MSICOLINFO_NAMES, names.put()), UINT(ERROR_SUCCESS));
    CHECK_EQ(MsiViewGetColumnInfo(view.h, MSICOLINFO_TYPES, types.put()), UINT(ERROR_SUCCESS));
    std::vector<std::string> n, t;
    for (UINT i = 1; i <= fieldCount(names.h); ++i) n.push_back(recordString(names.h, i));
    for (UINT i = 1; i <= fieldCount(types.h); ++i) t.push_back(recordString(types.h, i));
    CHECK((n == std::vector<std::string>{"Name", "Count", "Size", "Text", "Data"}));
    CHECK((t == std::vector<std::string>{"s72", "I2", "i4", "L0", "V0"}));

    Handle keys;
    CHECK_EQ(MsiDatabaseGetPrimaryKeysW(db.h, L"Pairs", keys.put()), UINT(ERROR_SUCCESS));
    CHECK_EQ(MsiRecordGetFieldCount(keys.h), UINT(2));
    CHECK_EQ(recordString(keys.h, 0), std::string("Pairs"));
    CHECK_EQ(recordString(keys.h, 1), std::string("A"));
    CHECK_EQ(recordString(keys.h, 2), std::string("B"));
    CHECK_EQ(MsiDatabaseGetPrimaryKeysW(db.h, L"Nothing", keys.put()), UINT(ERROR_INVALID_TABLE));
    CHECK_EQ(MsiDatabaseIsTablePersistentW(db.h, L"Things"), MSICONDITION_TRUE);
    CHECK_EQ(MsiDatabaseIsTablePersistentW(db.h, L"Nothing"), MSICONDITION_NONE);

    // _Tables lists the tables (here also _Validation, which the msi crate always has: README.md).
    bool sawThings = false, sawPairs = false;
    for (auto& row : query(db.h, L"SELECT `Name` FROM `_Tables`")) {
        sawThings = sawThings || row[0] == "Things";
        sawPairs = sawPairs || row[0] == "Pairs";
    }
    CHECK(sawThings && sawPairs);
    // _Streams: the stream of Things.Data has the name "Things.one".
    bool sawStream = false;
    for (auto& row : query(db.h, L"SELECT `Name`, `Data` FROM `_Streams`", true))
        sawStream = sawStream || (row[0] == "Things.one" && row[1] == std::string("<stream:\x00\x01\x02stream>", 18));
    CHECK(sawStream);

    // A short buffer: ERROR_MORE_DATA with the length without the terminating null.
    auto rows = query(db.h, L"SELECT `Text` FROM `Things`");
    {
        Handle v;
        MsiDatabaseOpenViewW(db.h, L"SELECT `Text` FROM `Things`", v.put());
        MsiViewExecute(v.h, 0);
        Handle r;
        CHECK_EQ(MsiViewFetch(v.h, r.put()), UINT(ERROR_SUCCESS));
        WCHAR small[4];
        DWORD len = 4;
        CHECK_EQ(MsiRecordGetStringW(r.h, 1, small, &len), UINT(ERROR_MORE_DATA));
        CHECK_EQ(len, DWORD(widen("plain text").size()));
        CHECK_EQ(MsiViewFetch(v.h, r.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiViewFetch(v.h, r.put()), UINT(ERROR_NO_MORE_ITEMS));
    }

    Handle sum;
    CHECK_EQ(MsiGetSummaryInformationW(db.h, nullptr, 0, sum.put()), UINT(ERROR_SUCCESS));
    UINT type = 0;
    INT value = 0;
    FILETIME ft{};
    WCHAR text[64];
    DWORD len = 64;
    CHECK_EQ(MsiSummaryInfoGetPropertyW(sum.h, kPidTitle, &type, &value, &ft, text, &len), UINT(ERROR_SUCCESS));
    CHECK_EQ(type, UINT(VT_LPSTR));
    CHECK_EQ(narrow(std::wstring(text, len)), std::string("Raw タイトル"));
    CHECK_EQ(MsiSummaryInfoGetPropertyW(sum.h, kPidPageCount, &type, &value, &ft, nullptr, nullptr), UINT(ERROR_SUCCESS));
    CHECK_EQ(type, UINT(VT_I4));
    CHECK_EQ(value, 500);
    CHECK_EQ(MsiSummaryInfoGetPropertyW(sum.h, kPidCreateDtm, &type, &value, &ft, nullptr, nullptr), UINT(ERROR_SUCCESS));
    CHECK_EQ(type, UINT(VT_FILETIME));
    CHECK_EQ(ft.dwLowDateTime, DWORD(0x12345678u));
    CHECK_EQ(ft.dwHighDateTime, DWORD(0x01D00000u));
    CHECK_EQ(MsiSummaryInfoGetPropertyW(sum.h, kPidSubject, &type, &value, &ft, nullptr, nullptr), UINT(ERROR_SUCCESS));
    CHECK_EQ(type, UINT(VT_EMPTY));
    // Read-only: no changes.
    CHECK(MsiSummaryInfoSetPropertyW(sum.h, kPidTitle, VT_LPSTR, 0, nullptr, L"x") != ERROR_SUCCESS);

    CHECK_EQ(MsiCloseHandle(123456789), UINT(ERROR_INVALID_HANDLE));
}

// An uncommitted new database is not left behind (msi.dll removes it when the handle closes).
void test_uncommitted_database() {
    auto dir = workDir("uncommitted");
    auto path = dir / "new.msi";
    {
        Handle db;
        CHECK_EQ(MsiOpenDatabaseW(widen(path.u8string()).c_str(), MSIDBOPEN_CREATE, db.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(exec(db.h, L"CREATE TABLE `T` (`K` CHAR(5) NOT NULL PRIMARY KEY `K`)"), UINT(ERROR_SUCCESS));
    }
    CHECK(!fs::exists(path));
    Handle db;
    CHECK_EQ(MsiOpenDatabaseW(widen((dir / "absent.msi").u8string()).c_str(), MSIDBOPEN_READONLY, db.put()),
             UINT(ERROR_OPEN_FAILED));
}

// A database in another code page: _ForceCodepage, as Writer.cpp sets it.
void test_codepage_database() {
    auto dir = workDir("codepage");
    auto path = widen((dir / "932.msi").u8string());
    writeFile(dir / "_ForceCodepage.idt", "\r\n\r\n932\t_ForceCodepage\r\n");
    {
        Handle db;
        CHECK_EQ(MsiOpenDatabaseW(path.c_str(), MSIDBOPEN_CREATE, db.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiDatabaseImportW(db.h, widen(dir.u8string()).c_str(), L"_ForceCodepage.idt"), UINT(ERROR_SUCCESS));
        CHECK_EQ(exec(db.h, L"CREATE TABLE `T` (`K` CHAR(20) NOT NULL PRIMARY KEY `K`)"), UINT(ERROR_SUCCESS));
        Handle view;
        MsiDatabaseOpenViewW(db.h, L"SELECT * FROM `T`", view.put());
        MsiViewExecute(view.h, 0);
        Handle rec(MsiCreateRecord(1));
        MsiRecordSetStringW(rec.h, 1, L"日本語ｶﾅ");
        CHECK_EQ(MsiViewModify(view.h, MSIMODIFY_INSERT, rec.h), UINT(ERROR_SUCCESS));
        // The summary strings are in the summary's code page (PID_CODEPAGE), as Writer.cpp sets it first: msi.dll
        // reads them so. (libmsi keeps the bytes it is given: the gnome backend converts them.)
        Handle sum;
        CHECK_EQ(MsiGetSummaryInformationW(db.h, nullptr, 20, sum.put()), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, 1, VT_I2, 932, nullptr, nullptr), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoSetPropertyW(sum.h, kPidSubject, VT_LPSTR, 0, nullptr, L"概要"), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiSummaryInfoPersist(sum.h), UINT(ERROR_SUCCESS));
        CHECK_EQ(MsiDatabaseCommit(db.h), UINT(ERROR_SUCCESS));
    }
    Handle db;
    CHECK_EQ(MsiOpenDatabaseW(path.c_str(), MSIDBOPEN_READONLY, db.put()), UINT(ERROR_SUCCESS));
    CHECK((query(db.h, L"SELECT `K` FROM `T`") == std::vector<std::vector<std::string>>{{"日本語ｶﾅ"}}));
    Handle sum;
    CHECK_EQ(MsiGetSummaryInformationW(db.h, nullptr, 0, sum.put()), UINT(ERROR_SUCCESS));
    UINT type = 0;
    INT value = 0;
    FILETIME ft{};
    WCHAR text[16];
    DWORD len = 16;
    CHECK_EQ(MsiSummaryInfoGetPropertyW(sum.h, kPidSubject, &type, &value, &ft, text, &len), UINT(ERROR_SUCCESS));
    CHECK_EQ(narrow(std::wstring(text, len)), std::string("概要"));
    // In the file: the Shift_JIS bytes of the subject (only there: no table has it), not its UTF-8 bytes.
    std::ifstream f(dir / "932.msi", std::ios::binary);
    std::string bytes((std::istreambuf_iterator<char>(f)), std::istreambuf_iterator<char>());
    CHECK(bytes.find("\x8a\x54\x97\x76") != std::string::npos);
    CHECK(bytes.find("\xe6\xa6\x82\xe8\xa6\x81") == std::string::npos);
}

void test_code_pages() {
    // Shift_JIS "日本" = 93 FA 96 7B.
    const char sjis[] = "\x93\xfa\x96\x7b";
    WCHAR wide[8] = {};
    CHECK_EQ(MultiByteToWideChar(932, 0, sjis, 4, nullptr, 0), 2);
    CHECK_EQ(MultiByteToWideChar(932, 0, sjis, 4, wide, 8), 2);
    CHECK_EQ(narrow(std::wstring(wide, 2)), std::string("日本"));
    CHECK_EQ(MultiByteToWideChar(932, 0, sjis, -1, wide, 8), 3);  // with the null
    // Too small.
    CHECK_EQ(MultiByteToWideChar(932, 0, sjis, 4, wide, 1), 0);
    CHECK_EQ(GetLastError(), DWORD(ERROR_INSUFFICIENT_BUFFER));
    // An invalid sequence with MB_ERR_INVALID_CHARS.
    CHECK_EQ(MultiByteToWideChar(932, MB_ERR_INVALID_CHARS, "\x81", 1, wide, 8), 0);
    CHECK_EQ(GetLastError(), DWORD(ERROR_NO_UNICODE_TRANSLATION));

    char mb[16] = {};
    BOOL used = TRUE;
    std::wstring nihon = widen("日本");
    CHECK_EQ(WideCharToMultiByte(932, WC_NO_BEST_FIT_CHARS, nihon.c_str(), int(nihon.size()), mb, 16, nullptr, &used), 4);
    CHECK_EQ(std::string(mb, 4), std::string(sjis, 4));
    CHECK(!used);
    // Not in windows-1252: the default character.
    std::wstring a = widen("aあ");
    CHECK_EQ(WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, a.c_str(), int(a.size()), mb, 16, nullptr, &used), 2);
    CHECK_EQ(std::string(mb, 2), std::string("a?"));
    CHECK(used);
    // windows-1252 has é at E9.
    std::wstring e = widen("é");
    CHECK_EQ(WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, e.c_str(), 1, mb, 16, nullptr, nullptr), 1);
    CHECK_EQ(mb[0], char(0xE9));
    // Thai (874) and Cyrillic (1251).
    CHECK_EQ(MultiByteToWideChar(874, 0, "\xa1", 1, wide, 8), 1);
    CHECK_EQ(narrow(std::wstring(wide, 1)), std::string("ก"));
    CHECK_EQ(MultiByteToWideChar(1251, 0, "\xc4", 1, wide, 8), 1);
    CHECK_EQ(narrow(std::wstring(wide, 1)), std::string("Д"));

    // The corrections (porting/common/data/codepages-<converter>.tsv, compiled into the layer): every character
    // of the table is not representable, as Windows answers; the rest of the text is converted as before.
    // (A build without its table checks nothing here; the code page check of scripts/test.sh build fails for it.)
    for (size_t i = 0; i < winapi_codepage_correction_count; ++i) {
        UINT cp = winapi_codepage_corrections[i] >> 16;
        const wchar_t text[] = {L'a', wchar_t(winapi_codepage_corrections[i] & 0xFFFF), L'b', 0};
        used = FALSE;
        int n = WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, text, 3, mb, 16, nullptr, &used);
        bool ok = n == 3 && std::string(mb, 3) == "a?b" && used;
        used = FALSE;
        ok = ok && WideCharToMultiByte(cp, WC_NO_BEST_FIT_CHARS, text, -1, nullptr, 0, nullptr, &used) == 4 && used;
        CHECK(ok);
        if (!ok) std::fprintf(stderr, "  code page %u, U+%04X\n", cp, unsigned(text[1]));
    }
    // The same characters elsewhere, and their neighbours, are left alone.
    std::wstring zh = widen("中文");
    used = TRUE;
    CHECK_EQ(WideCharToMultiByte(936, WC_NO_BEST_FIT_CHARS, zh.c_str(), int(zh.size()), mb, 16, nullptr, &used), 4);
    CHECK(!used);
    used = TRUE;
    CHECK_EQ(WideCharToMultiByte(950, WC_NO_BEST_FIT_CHARS, zh.c_str(), int(zh.size()), mb, 16, nullptr, &used), 4);
    CHECK(!used);
    const wchar_t oslash[] = {0x00F8};
    used = TRUE;
    CHECK_EQ(WideCharToMultiByte(1252, WC_NO_BEST_FIT_CHARS, oslash, 1, mb, 16, nullptr, &used), 1);
    CHECK(!used);

    CHECK(IsDBCSLeadByteEx(932, 0x93));
    CHECK(!IsDBCSLeadByteEx(932, 0x41));
    CHECK(!IsDBCSLeadByteEx(932, 0xA1));  // half-width katakana
    CHECK(IsDBCSLeadByteEx(936, 0xB0));
    CHECK(!IsDBCSLeadByteEx(1252, 0x93));
}

} // namespace

int main(int argc, char** argv) {
    if (argc != 2) {
        std::fprintf(stderr, "usage: kompou_backend_tests <work dir>\n");
        return 2;
    }
    g_work = fs::absolute(fs::u8path(argv[1]));
    std::error_code ec;
    fs::remove_all(g_work, ec);
    fs::create_directories(g_work);

    const std::pair<const char*, void (*)()> tests[] = {
        {"build_and_read_back", test_build_and_read_back},
        {"cabinets", test_cabinets},
        {"raw_database", test_raw_database},
        {"uncommitted_database", test_uncommitted_database},
        {"codepage_database", test_codepage_database},
        {"code_pages", test_code_pages},
    };
    for (auto& [name, fn] : tests) {
        int before = g_failures;
        try {
            fn();
        } catch (const FatalError& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.diag.message.c_str());
        } catch (const std::exception& e) {
            ++g_failures;
            std::fprintf(stderr, "  %s: %s\n", name, e.what());
        }
        std::printf("%s %s\n", g_failures == before ? "PASS" : "FAIL", name);
    }
    std::printf("%d checks, %d failures\n", g_checks, g_failures);
    return g_failures == 0 ? 0 : 1;
}
