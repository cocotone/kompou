#include "msi/Writer.h"

#include "msi/MsiHandle.h"

#include <wtypes.h>

#include <filesystem>
#include <fstream>

#pragma comment(lib, "msi.lib")

namespace fs = std::filesystem;

namespace kompou::msi {

std::string lastMsiError() {
    Handle rec(MsiGetLastErrorRecord());
    if (!rec) return {};
    DWORD len = 0;
    MsiFormatRecordW(0, rec.get(), (LPWSTR)L"", &len);
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiFormatRecordW(0, rec.get(), buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

void check(UINT rc, const std::string& what) {
    if (rc == ERROR_SUCCESS) return;
    auto detail = lastMsiError();
    throw FatalError("KOMPOU3000", what + " failed (Windows Installer error " + std::to_string(rc) + ")" +
                                      (detail.empty() ? "" : ": " + detail),
                     "Check that the output path is writable and not open in another program (e.g. Orca).");
}

std::string recordString(MSIHANDLE rec, unsigned field) {
    DWORD len = 0;
    WCHAR empty[1] = {};
    UINT rc = MsiRecordGetStringW(rec, field, empty, &len);
    if (rc != ERROR_MORE_DATA && rc != ERROR_SUCCESS) return {};
    std::wstring buf(size_t(len) + 1, L'\0');
    len = DWORD(buf.size());
    MsiRecordGetStringW(rec, field, buf.data(), &len);
    buf.resize(len);
    return narrow(buf);
}

namespace {

void setFileTime(MSIHANDLE sum, UINT pid, int64_t ft) {
    FILETIME f;
    if (ft == 0) {
        GetSystemTimeAsFileTime(&f);
    } else {
        f.dwLowDateTime = DWORD(ft & 0xFFFFFFFF);
        f.dwHighDateTime = DWORD(uint64_t(ft) >> 32);
    }
    check(MsiSummaryInfoSetPropertyW(sum, pid, VT_FILETIME, 0, &f, nullptr), "MsiSummaryInfoSetProperty");
}

void setString(MSIHANDLE sum, UINT pid, const std::string& v) {
    if (v.empty()) return;
    check(MsiSummaryInfoSetPropertyW(sum, pid, VT_LPSTR, 0, nullptr, widen(v).c_str()), "MsiSummaryInfoSetProperty");
}

void setInt(MSIHANDLE sum, UINT pid, UINT vt, int v) {
    check(MsiSummaryInfoSetPropertyW(sum, pid, vt, v, nullptr, nullptr), "MsiSummaryInfoSetProperty");
}

void execSql(MSIHANDLE db, const std::string& sql) {
    Handle view;
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "MsiDatabaseOpenView(" + sql + ")");
    check(MsiViewExecute(view.get(), 0), "MsiViewExecute(" + sql + ")");
}

void insertRows(MSIHANDLE db, const Table& t) {
    Handle view;
    std::string sql = "SELECT * FROM `" + t.def.name + "`";
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "MsiDatabaseOpenView(" + sql + ")");
    check(MsiViewExecute(view.get(), 0), "MsiViewExecute(" + sql + ")");
    for (size_t ri = 0; ri < t.rows.size(); ++ri) {
        auto& row = t.rows[ri];
        Handle rec(MsiCreateRecord(UINT(row.size())));
        for (size_t ci = 0; ci < row.size(); ++ci) {
            auto field = UINT(ci + 1);
            auto& cell = row[ci];
            if (auto s = std::get_if<std::string>(&cell)) {
                check(MsiRecordSetStringW(rec.get(), field, widen(*s).c_str()), "MsiRecordSetString");
            } else if (auto i = std::get_if<int>(&cell)) {
                check(MsiRecordSetInteger(rec.get(), field, *i), "MsiRecordSetInteger");
            } else if (auto f = std::get_if<StreamSource>(&cell)) {
                check(MsiRecordSetStreamW(rec.get(), field, widen(f->path).c_str()),
                      "MsiRecordSetStream(" + f->path + ")");
            }
        }
        UINT rc = MsiViewModify(view.get(), MSIMODIFY_INSERT, rec.get());
        if (rc != ERROR_SUCCESS) {
            std::string key = row.empty() ? "" : cellToString(row[0]);
            throw FatalError(Diagnostic{Severity::Error, "KOMPOU3002", t.rowOrigins[ri],
                                        "could not insert row '" + key + "' into table " + t.def.name +
                                            " (Windows Installer error " + std::to_string(rc) + ") " + lastMsiError(),
                                        "Check for duplicate primary keys or values of the wrong type in this row."});
        }
    }
}

} // namespace

void writeDatabase(const Database& db, const std::string& path, Diagnostics& diags) {
    // Every string must be representable in the database code page (Windows Installer
    // reference: "Code Page Handling"), otherwise msi.dll silently stores '?'.
    for (auto& [name, t] : db.tables) {
        for (size_t ri = 0; ri < t.rows.size(); ++ri)
            for (auto& cell : t.rows[ri])
                if (auto s = std::get_if<std::string>(&cell); s && !representable(*s, db.codepage)) {
                    diags.error("KOMPOU3001", t.rowOrigins[ri].empty() ? "table " + name : t.rowOrigins[ri],
                                "text '" + *s + "' cannot be represented in database code page " + std::to_string(db.codepage),
                                "Set product.codepage to a code page that contains these characters\n"
                                "(e.g. 932 for Japanese, 936 Simplified Chinese, 949 Korean, 1251 Cyrillic) and set\n"
                                "product.language to the matching LCID (e.g. 1041 for Japanese).");
                    return;
                }
    }

    std::error_code ec;
    fs::remove(fs::u8path(path), ec);
    auto parent = fs::u8path(path).parent_path();
    if (!parent.empty()) fs::create_directories(parent, ec);

    Handle hdb;
    check(MsiOpenDatabaseW(widen(path).c_str(), MSIDBOPEN_CREATE, hdb.put()), "MsiOpenDatabase(" + path + ")");

    // Database code page: imported through the special _ForceCodepage table
    // (Windows Installer reference: "_ForceCodepage").
    {
        auto tmp = fs::temp_directory_path() / ("kompou-cp-" + std::to_string(GetCurrentProcessId()));
        fs::create_directories(tmp);
        {
            std::ofstream f(tmp / "_ForceCodepage.idt", std::ios::binary);
            f << "\r\n\r\n" << db.codepage << "\t_ForceCodepage\r\n";
        }
        UINT rc = MsiDatabaseImportW(hdb.get(), tmp.wstring().c_str(), L"_ForceCodepage.idt");
        fs::remove_all(tmp, ec);
        check(rc, "setting database code page " + std::to_string(db.codepage));
    }

    // Tables + _Validation rows describing every column (used by ICE03 and friends).
    Table validation{*findStandardTable("_Validation"), {}, {}};
    for (auto& [name, t] : db.tables) {
        if (name == "_Validation") continue;
        execSql(hdb.get(), t.def.createSql());
        insertRows(hdb.get(), t);
        for (auto& c : t.def.columns) {
            Row r(validation.def.columns.size());
            r[0] = name;
            r[1] = c.name;
            r[2] = std::string(c.nullable ? "Y" : "N");
            if (!c.vMinValue.empty()) r[3] = std::stoi(c.vMinValue);
            if (!c.vMaxValue.empty()) r[4] = std::stoi(c.vMaxValue);
            if (!c.vKeyTable.empty()) r[5] = c.vKeyTable;
            if (!c.vKeyColumn.empty()) r[6] = std::stoi(c.vKeyColumn);
            if (!c.vCategory.empty()) r[7] = c.vCategory;
            if (!c.vSet.empty()) r[8] = c.vSet;
            validation.addRow(std::move(r));
        }
    }
    execSql(hdb.get(), validation.def.createSql());
    insertRows(hdb.get(), validation);

    // Extra streams (e.g. the embedded cabinet referenced as "#product.cab" by the Media table).
    if (!db.streams.empty()) {
        Handle view;
        check(MsiDatabaseOpenViewW(hdb.get(), L"SELECT `Name`, `Data` FROM `_Streams`", view.put()), "open _Streams");
        check(MsiViewExecute(view.get(), 0), "execute _Streams");
        for (auto& [name, file] : db.streams) {
            Handle rec(MsiCreateRecord(2));
            check(MsiRecordSetStringW(rec.get(), 1, widen(name).c_str()), "MsiRecordSetString");
            check(MsiRecordSetStreamW(rec.get(), 2, widen(file).c_str()), "MsiRecordSetStream(" + file + ")");
            check(MsiViewModify(view.get(), MSIMODIFY_INSERT, rec.get()), "insert stream " + name);
        }
    }

    // Summary Information Stream (Windows Installer reference: "Summary Information Stream Property Set").
    {
        Handle sum;
        check(MsiGetSummaryInformationW(hdb.get(), nullptr, 20, sum.put()), "MsiGetSummaryInformation");
        auto& s = db.summary;
        setInt(sum.get(), 1 /*PID_CODEPAGE*/, VT_I2, s.codepage);
        setString(sum.get(), 2 /*PID_TITLE*/, s.title);
        setString(sum.get(), 3 /*PID_SUBJECT*/, s.subject);
        setString(sum.get(), 4 /*PID_AUTHOR*/, s.author);
        setString(sum.get(), 5 /*PID_KEYWORDS*/, s.keywords);
        setString(sum.get(), 6 /*PID_COMMENTS*/, s.comments);
        setString(sum.get(), 7 /*PID_TEMPLATE*/, s.templ);
        setString(sum.get(), 8 /*PID_LASTAUTHOR*/, s.lastAuthor);
        setString(sum.get(), 9 /*PID_REVNUMBER*/, s.revisionNumber);
        setFileTime(sum.get(), 12 /*PID_CREATE_DTM*/, s.fileTime);
        setFileTime(sum.get(), 13 /*PID_LASTSAVE_DTM*/, s.fileTime);
        setInt(sum.get(), 14 /*PID_PAGECOUNT*/, VT_I4, s.pageCount);
        setInt(sum.get(), 15 /*PID_WORDCOUNT*/, VT_I4, s.wordCount);
        setString(sum.get(), 18 /*PID_APPNAME*/, s.appName);
        setInt(sum.get(), 19 /*PID_SECURITY*/, VT_I4, s.security);
        check(MsiSummaryInfoPersist(sum.get()), "MsiSummaryInfoPersist");
    }

    check(MsiDatabaseCommit(hdb.get()), "MsiDatabaseCommit");
}

} // namespace kompou::msi
