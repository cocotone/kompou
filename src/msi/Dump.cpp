#include "msi/Dump.h"

#include "core/Text.h"
#include "core/Uuid.h"
#include "msi/MsiHandle.h"
#include "msi/PeMeaning.h"

#include <wtypes.h>

#include <algorithm>

namespace kompou::msi {

namespace {

std::vector<std::string> query1(MSIHANDLE db, const std::string& sql) {
    std::vector<std::string> out;
    Handle view;
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "MsiDatabaseOpenView(" + sql + ")");
    check(MsiViewExecute(view.get(), 0), "MsiViewExecute");
    for (;;) {
        Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        out.push_back(recordString(rec.get(), 1));
    }
    return out;
}

void readStream(MSIHANDLE rec, unsigned field, SnapshotCell& cell) {
    std::string data;
    char buf[65536];
    for (;;) {
        DWORD n = sizeof buf;
        if (MsiRecordReadStream(rec, field, buf, &n) != ERROR_SUCCESS || n == 0) break;
        data.append(buf, n);
    }
    auto h = sha1(data);
    static const char* hex = "0123456789abcdef";
    std::string hs;
    for (auto b : h) {
        hs += hex[b >> 4];
        hs += hex[b & 15];
    }
    cell.text = std::to_string(data.size()) + ":" + hs;
    cell.pe = peMeaningJson(data);
}

std::vector<std::pair<std::string, std::string>> readSummary(MSIHANDLE db, bool includeVolatile) {
    std::vector<std::pair<std::string, std::string>> out;
    Handle sum;
    if (MsiGetSummaryInformationW(db, nullptr, 0, sum.put()) != ERROR_SUCCESS) return out;
    struct P { UINT pid; const char* name; bool isVolatile; };
    const P props[] = {{1, "Codepage", false}, {2, "Title", false}, {3, "Subject", false}, {4, "Author", false},
                       {5, "Keywords", false}, {6, "Comments", false}, {7, "Template", false}, {8, "LastAuthor", false},
                       {9, "PackageCode", true}, {12, "CreateTime", true}, {13, "LastSaveTime", true},
                       {14, "PageCount", false}, {15, "WordCount", false}, {18, "AppName", false}, {19, "Security", false}};
    for (auto& p : props) {
        if (p.isVolatile && !includeVolatile) continue;
        UINT type = 0;
        INT ival = 0;
        FILETIME ft{};
        DWORD len = 0;
        WCHAR empty[1] = {};
        MsiSummaryInfoGetPropertyW(sum.get(), p.pid, &type, &ival, &ft, empty, &len);
        std::string value;
        if (type == VT_LPSTR) {
            std::wstring buf(size_t(len) + 1, L'\0');
            len = DWORD(buf.size());
            MsiSummaryInfoGetPropertyW(sum.get(), p.pid, &type, &ival, &ft, buf.data(), &len);
            buf.resize(len);
            value = jsonQuote(narrow(buf));
        } else if (type == VT_I2 || type == VT_I4) {
            value = std::to_string(ival);
        } else if (type == VT_FILETIME) {
            SYSTEMTIME st{};
            FileTimeToSystemTime(&ft, &st);
            char b[64];
            snprintf(b, sizeof b, "\"%04d-%02d-%02dT%02d:%02d:%02dZ\"", st.wYear, st.wMonth, st.wDay, st.wHour, st.wMinute,
                     st.wSecond);
            value = b;
        } else {
            continue;
        }
        out.emplace_back(p.name, value);
    }
    return out;
}

} // namespace

std::string SnapshotCell::json(bool withPe) const {
    switch (kind) {
        case Kind::Null: return "null";
        case Kind::Integer: return text;
        case Kind::String: return jsonQuote(text);
        case Kind::Stream: {
            auto colon = text.find(':');
            return "{\"bytes\":" + text.substr(0, colon) + ",\"sha1\":\"" + text.substr(colon + 1) + "\"" +
                   (withPe && !pe.empty() ? ",\"pe\":" + pe : "") + "}";
        }
    }
    return "null";
}

int SnapshotTable::column(const std::string& name) const {
    for (size_t i = 0; i < columns.size(); ++i)
        if (columns[i] == name) return int(i);
    return -1;
}

std::string SnapshotTable::get(const std::string& key, const std::string& col) const {
    auto it = rows.find(key);
    int c = column(col);
    if (it == rows.end() || c < 0) return {};
    return it->second[size_t(c)].text;
}

std::string Snapshot::property(const std::string& name) const {
    auto t = table("Property");
    return t ? t->get(name, "Value") : std::string();
}

std::map<std::string, std::string> readBinaryStreams(const std::string& msiPath, const std::set<std::string>& names) {
    std::map<std::string, std::string> out;
    Handle db;
    check(MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_READONLY, db.put()), "MsiOpenDatabase(" + msiPath + ")");
    Handle view;
    if (MsiDatabaseOpenViewW(db.get(), L"SELECT `Name`, `Data` FROM `Binary`", view.put()) != ERROR_SUCCESS) return out;
    MsiViewExecute(view.get(), 0);
    for (;;) {
        Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        std::string name = recordString(rec.get(), 1);
        if (!names.count(name)) continue;
        std::string data;
        char buf[65536];
        for (;;) {
            DWORD n = sizeof buf;
            if (MsiRecordReadStream(rec.get(), 2, buf, &n) != ERROR_SUCCESS || n == 0) break;
            data.append(buf, n);
        }
        out[name] = data;
    }
    return out;
}

Snapshot readSnapshot(const std::string& msiPath, const DumpOptions& opt) {
    Handle db;
    check(MsiOpenDatabaseW(widen(msiPath).c_str(), MSIDBOPEN_READONLY, db.put()), "MsiOpenDatabase(" + msiPath + ")");
    Snapshot snap;
    snap.summary = readSummary(db.get(), opt.includeVolatile);

    size_t text = 0;
    auto names = query1(db.get(), "SELECT `Name` FROM `_Tables`");
    for (auto& name : names) {
        if (name == "_Validation" && !opt.includeValidation) continue;
        Handle view;
        std::string sql = "SELECT * FROM `" + name + "`";
        check(MsiDatabaseOpenViewW(db.get(), widen(sql).c_str(), view.put()), "MsiDatabaseOpenView(" + sql + ")");
        check(MsiViewExecute(view.get(), 0), "MsiViewExecute");
        Handle names_, types_;
        MsiViewGetColumnInfo(view.get(), MSICOLINFO_NAMES, names_.put());
        MsiViewGetColumnInfo(view.get(), MSICOLINFO_TYPES, types_.put());
        UINT n = MsiRecordGetFieldCount(names_.get());
        SnapshotTable t;
        for (UINT i = 1; i <= n; ++i) {
            t.columns.push_back(recordString(names_.get(), i));
            t.types.push_back(recordString(types_.get(), i));
        }
        t.isKey.assign(n, false);
        Handle pk;
        if (MsiDatabaseGetPrimaryKeysW(db.get(), widen(name).c_str(), pk.put()) == ERROR_SUCCESS) {
            UINT k = MsiRecordGetFieldCount(pk.get());
            for (UINT i = 1; i <= k; ++i) {
                auto kn = recordString(pk.get(), i);
                for (UINT c = 0; c < n; ++c)
                    if (t.columns[c] == kn) t.isKey[c] = true;
            }
        }
        for (;;) {
            Handle rec;
            if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
            std::vector<SnapshotCell> cells(n);
            std::string key;
            for (UINT c = 0; c < n; ++c) {
                auto& cell = cells[c];
                char kind = char(tolower(t.types[c].empty() ? 's' : t.types[c][0]));
                if (MsiRecordIsNull(rec.get(), c + 1)) cell.kind = SnapshotCell::Kind::Null;
                else if (kind == 'i') {
                    cell.kind = SnapshotCell::Kind::Integer;
                    cell.text = std::to_string(MsiRecordGetInteger(rec.get(), c + 1));
                } else if (kind == 'v') {
                    cell.kind = SnapshotCell::Kind::Stream;
                    readStream(rec.get(), c + 1, cell);
                } else {
                    cell.kind = SnapshotCell::Kind::String;
                    cell.text = recordString(rec.get(), c + 1);
                }
                if (t.isKey[c]) key += (key.empty() ? "" : "/") + cell.text;
                text += cell.text.size() + cell.pe.size();
            }
            text += key.size();
            if (text > opt.maxText)
                throw FatalError("KOMPOU3003", "the tables of " + msiPath + " have more than " +
                                                   std::to_string(opt.maxText / (1024 * 1024)) + " MB of text",
                                 "The package is damaged, or made to use up the memory: do not trust it if it is not yours.");
            t.rows[key] = std::move(cells);
        }
        snap.tables.emplace(name, std::move(t));
    }
    return snap;
}

std::string snapshotJson(const Snapshot& s) {
    std::string out = "{\n  \"summary\": {";
    for (size_t i = 0; i < s.summary.size(); ++i)
        out += std::string(i ? ",\n    " : "\n    ") + jsonQuote(s.summary[i].first) + ": " + s.summary[i].second;
    out += "\n  },\n  \"tables\": {";
    bool firstTable = true;
    for (auto& [name, t] : s.tables) {
        out += std::string(firstTable ? "\n" : ",\n") + "    " + jsonQuote(name) + ": {\n      \"columns\": [";
        for (size_t c = 0; c < t.columns.size(); ++c)
            out += std::string(c ? ", " : "") + "{\"name\": " + jsonQuote(t.columns[c]) + ", \"type\": " +
                   jsonQuote(t.types[c]) + (t.isKey[c] ? ", \"key\": true" : "") + "}";
        out += "],\n      \"rows\": [";
        bool firstRow = true;
        for (auto& [key, cells] : t.rows) {
            std::string json = "{";
            for (size_t c = 0; c < cells.size(); ++c)
                json += (c ? ", " : "") + jsonQuote(t.columns[c]) + ": " + cells[c].json(true);
            json += "}";
            out += std::string(firstRow ? "\n        " : ",\n        ") + json;
            firstRow = false;
        }
        out += t.rows.empty() ? "]\n    }" : "\n      ]\n    }";
        firstTable = false;
    }
    out += "\n  }\n}\n";
    return out;
}

} // namespace kompou::msi
