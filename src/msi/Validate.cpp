#include "msi/Validate.h"

#include "core/Paths.h"
#include "msi/Cabinet.h"
#include "msi/MsiHandle.h"

#include <objbase.h>

#include <algorithm>
#include <cstdlib>
#include <filesystem>
#include <map>
#include <set>

namespace fs = std::filesystem;

namespace kompou::msi {

namespace {

int WINAPI iceUiHandler(LPVOID ctx, UINT messageType, LPCWSTR message) {
    auto* out = static_cast<std::vector<IceMessage>*>(ctx);
    UINT mt = messageType & 0xFF000000;
    if (!message) return 0;
    static const bool debug = std::getenv("KOMPOU_ICE_DEBUG") != nullptr;
    if (debug) fprintf(stderr, "[ui %08x] %s\n", messageType, narrow(message).c_str());
    if (mt != INSTALLMESSAGE_USER && mt != INSTALLMESSAGE_WARNING && mt != INSTALLMESSAGE_ERROR &&
        mt != INSTALLMESSAGE_INFO)
        return 0;
    std::string text = narrow(message);
    if (text.rfind("ICE", 0) != 0) return mt == INSTALLMESSAGE_INFO ? 0 : IDOK;
    auto f = split(text, '\t');
    if (f.size() < 3 || f[0].size() > 8) return mt == INSTALLMESSAGE_INFO ? 0 : IDOK;
    IceMessage m;
    m.ice = f[0];
    m.type = f[1].empty() ? 3 : std::atoi(f[1].c_str());
    m.description = f[2];
    if (f.size() > 3) m.helpUrl = f[3];
    if (f.size() > 4) m.table = f[4];
    if (f.size() > 5) m.column = f[5];
    for (size_t i = 6; i < f.size(); ++i) m.keys.push_back(f[i]);
    out->push_back(std::move(m));
    return IDOK;
}

struct ColumnInfo {
    std::vector<std::string> names, types;
    bool operator==(const ColumnInfo&) const = default;
};

ColumnInfo columnInfo(MSIHANDLE db, const std::string& table) {
    ColumnInfo ci;
    Handle view;
    std::string sql = "SELECT * FROM `" + table + "`";
    if (MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()) != ERROR_SUCCESS) return ci;
    Handle n, t;
    MsiViewGetColumnInfo(view.get(), MSICOLINFO_NAMES, n.put());
    MsiViewGetColumnInfo(view.get(), MSICOLINFO_TYPES, t.put());
    UINT count = MsiRecordGetFieldCount(n.get());
    for (UINT i = 1; i <= count; ++i) {
        ci.names.push_back(recordString(n.get(), i));
        ci.types.push_back(toLowerAscii(recordString(t.get(), i)));
    }
    return ci;
}

bool tableExists(MSIHANDLE db, const std::string& table) {
    return MsiDatabaseIsTablePersistentW(db, widen(table).c_str()) == MSICONDITION_TRUE;
}

std::vector<std::string> tableNames(MSIHANDLE db) {
    std::vector<std::string> out;
    Handle view;
    if (MsiDatabaseOpenViewW(db, L"SELECT `Name` FROM `_Tables`", view.put()) != ERROR_SUCCESS) return out;
    MsiViewExecute(view.get(), 0);
    for (;;) {
        Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        out.push_back(recordString(rec.get(), 1));
    }
    return out;
}

void exec(MSIHANDLE db, const std::string& sql) {
    Handle view;
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "MsiDatabaseOpenView(" + sql + ")");
    check(MsiViewExecute(view.get(), 0), "MsiViewExecute(" + sql + ")");
}

/// Tables that exist in both databases with different column definitions (e.g. our
/// CustomAction has the newer ExtendedType column while darice.cub's does not) make
/// MsiDatabaseMerge fail. Such tables are dropped from the copy before merging and their
/// rows re-inserted afterwards into the cub's definition (columns matched by name).
struct SavedTable {
    std::string name;
    ColumnInfo cols;
    std::vector<std::vector<std::pair<bool, std::string>>> rows;  // (isInt, value) ; null => empty string w/ isInt=false
    std::vector<std::vector<bool>> nulls;
};

SavedTable saveAndDrop(MSIHANDLE db, const std::string& table) {
    SavedTable st;
    st.name = table;
    st.cols = columnInfo(db, table);
    Handle view;
    std::string sql = "SELECT * FROM `" + table + "`";
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "open " + table);
    check(MsiViewExecute(view.get(), 0), "execute " + table);
    for (;;) {
        Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        std::vector<std::pair<bool, std::string>> row;
        std::vector<bool> nulls;
        for (UINT i = 1; i <= st.cols.names.size(); ++i) {
            bool isInt = !st.cols.types[i - 1].empty() && st.cols.types[i - 1][0] == 'i';
            nulls.push_back(MsiRecordIsNull(rec.get(), i) != FALSE);
            row.emplace_back(isInt, isInt ? std::to_string(MsiRecordGetInteger(rec.get(), i)) : recordString(rec.get(), i));
        }
        st.rows.push_back(std::move(row));
        st.nulls.push_back(std::move(nulls));
    }
    view.reset();
    exec(db, "DROP TABLE `" + table + "`");
    return st;
}

void restore(MSIHANDLE db, const SavedTable& st) {
    auto now = columnInfo(db, st.name);
    Handle view;
    std::string sql = "SELECT * FROM `" + st.name + "`";
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "open " + st.name);
    check(MsiViewExecute(view.get(), 0), "execute " + st.name);
    for (size_t r = 0; r < st.rows.size(); ++r) {
        Handle rec(MsiCreateRecord(UINT(now.names.size())));
        for (size_t c = 0; c < now.names.size(); ++c) {
            for (size_t o = 0; o < st.cols.names.size(); ++o) {
                if (st.cols.names[o] != now.names[c] || st.nulls[r][o]) continue;
                auto& [isInt, v] = st.rows[r][o];
                if (isInt) MsiRecordSetInteger(rec.get(), UINT(c + 1), std::atoi(v.c_str()));
                else MsiRecordSetStringW(rec.get(), UINT(c + 1), widen(v).c_str());
            }
        }
        MsiViewModify(view.get(), MSIMODIFY_INSERT, rec.get());
    }
    // Remove _Validation rows for columns that no longer exist (avoids ICE06 noise).
    for (auto& oldName : st.cols.names) {
        bool present = false;
        for (auto& n : now.names) present |= n == oldName;
        if (!present)
            exec(db, "DELETE FROM `_Validation` WHERE `Table`='" + st.name + "' AND `Column`='" + oldName + "'");
    }
}

std::set<std::string> firstColumn(MSIHANDLE db, const std::string& table) {
    std::set<std::string> out;
    if (!tableExists(db, table)) return out;
    auto columns = columnInfo(db, table);
    if (columns.names.empty()) return out;
    Handle view;
    std::string sql = "SELECT `" + columns.names[0] + "` FROM `" + table + "`";
    check(MsiDatabaseOpenViewW(db, widen(sql).c_str(), view.put()), "open " + table);
    check(MsiViewExecute(view.get(), 0), "execute " + table);
    for (;;) {
        Handle rec;
        if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
        out.insert(recordString(rec.get(), 1));
    }
    return out;
}

/// The validation runs the custom actions that the merged _ICESequence names, on this computer, and in a merge the rows of
/// the package win. A package must not bring any of them: checking a package would run its code.
void refuseOwnIces(MSIHANDLE db, MSIHANDLE cub, const std::string& msiPath) {
    auto refuse = [&](const std::string& what) {
        throw FatalError("KOMPOU5004", msiPath + " has " + what + ", which ICE validation would run from the package",
                         "Validation runs only the actions of the .cub file. Take it out of the package, or give the custom action\n"
                         "or the binary another name. If the package is not yours, do not trust it.");
    };
    for (auto& t : tableNames(db))
        if (startsWith(t, "_ICE")) refuse("the table " + t);
    for (const char* table : {"CustomAction", "Binary"}) {
        auto own = firstColumn(db, table);
        for (auto& key : firstColumn(cub, table))
            if (own.count(key)) refuse("the " + std::string(table) + " row " + key);
    }
}

} // namespace

std::vector<IceMessage> runIceValidation(const std::string& msiPath, const std::string& cubPath) {
    PrivateFolder tmp("ice");
    auto copy = tmp.path / "package.msi";
    fs::copy_file(fs::u8path(msiPath), copy, fs::copy_options::overwrite_existing);

    std::vector<IceMessage> messages;
    {
        Handle db, cub;
        check(MsiOpenDatabaseW(copy.wstring().c_str(), MSIDBOPEN_TRANSACT, db.put()), "MsiOpenDatabase(" + msiPath + ")");
        check(MsiOpenDatabaseW(widen(cubPath).c_str(), MSIDBOPEN_READONLY, cub.put()), "MsiOpenDatabase(" + cubPath + ")");

        refuseOwnIces(db.get(), cub.get(), msiPath);

        std::vector<SavedTable> saved;
        for (auto& t : tableNames(cub.get())) {
            if (t == "_Validation" || !tableExists(db.get(), t)) continue;
            if (!(columnInfo(db.get(), t) == columnInfo(cub.get(), t))) saved.push_back(saveAndDrop(db.get(), t));
        }
        UINT rc = MsiDatabaseMergeW(db.get(), cub.get(), L"_MergeErrors");
        // ERROR_FUNCTION_FAILED = row conflicts (e.g. differing _Validation descriptions); the
        // package's rows win, which is what we want.
        if (rc != ERROR_SUCCESS && rc != ERROR_FUNCTION_FAILED)
            check(rc, "merging " + cubPath + " into the package");
        for (auto& s : saved) restore(db.get(), s);
        if (tableExists(db.get(), "_MergeErrors")) exec(db.get(), "DROP TABLE `_MergeErrors`");
        check(MsiDatabaseCommit(db.get()), "MsiDatabaseCommit");

        // ICE custom actions (DLL and script) need COM on the calling thread.
        HRESULT hrCom = CoInitializeEx(nullptr, COINIT_APARTMENTTHREADED);
        MsiSetInternalUI(INSTALLUILEVEL_NONE, nullptr);
        auto prev = MsiSetExternalUIW(iceUiHandler,
                                      INSTALLLOGMODE_USER | INSTALLLOGMODE_ERROR | INSTALLLOGMODE_WARNING |
                                          INSTALLLOGMODE_INFO,
                                      &messages);
        Handle pkg;
        std::wstring handleRef = L"#" + std::to_wstring(db.get());
        // Note: MSIOPENPACKAGEFLAGS_IGNOREMACHINESTATE would create a restricted engine that does not
        // run custom actions, so the ICEs would silently be skipped.
        UINT orc = MsiOpenPackageW(handleRef.c_str(), pkg.put());
        if (orc == ERROR_SUCCESS) {
            UINT src = MsiSequenceW(pkg.get(), L"_ICESequence", 0);
            if (src != ERROR_SUCCESS)
                messages.push_back({"ICE??", 0, "_ICESequence returned error " + std::to_string(src), "", "", "", {}});
        }
        pkg.reset();
        MsiSetExternalUIW(prev, 0, nullptr);
        if (SUCCEEDED(hrCom)) CoUninitialize();
        if (orc != ERROR_SUCCESS)
            check(orc, "MsiOpenPackage (validation copy)");
    }
    return messages;
}

std::string locateDariceCub(const std::string& explicitPath, Diagnostics& diags) {
    std::error_code ec;
    if (!explicitPath.empty()) {
        if (fs::is_regular_file(fs::u8path(explicitPath), ec)) return explicitPath;
        diags.error("KOMPOU5001", "--cub", "cub file not found: " + explicitPath, "Pass the path of darice.cub.");
        return {};
    }
    if (const char* env = std::getenv("KOMPOU_CUB"); env && *env && fs::is_regular_file(fs::u8path(env), ec)) return env;

    fs::path cacheDir;
    if (const char* la = std::getenv("LOCALAPPDATA")) cacheDir = fs::u8path(la) / "kompou";
    else cacheDir = fs::temp_directory_path() / "kompou";
    auto cached = cacheDir / "darice.cub";
    if (fs::is_regular_file(cached, ec)) return cached.u8string();

    // Windows SDK: the cub files ship inside MsiVal2-<arch>_<lang>.msi (external cabinets next to it).
    std::vector<fs::path> candidates;
    for (const char* root : {"C:\\Program Files (x86)\\Windows Kits\\10\\bin", "C:\\Program Files\\Windows Kits\\10\\bin"}) {
        if (!fs::is_directory(root, ec)) continue;
        for (auto& ver : fs::directory_iterator(root, ec)) {
            auto x86 = ver.path() / "x86";
            if (!fs::is_directory(x86, ec)) continue;
            for (auto& f : fs::directory_iterator(x86, ec)) {
                auto n = toLowerAscii(f.path().filename().u8string());
                if (n.rfind("msival2", 0) == 0 && endsWith(n, ".msi")) candidates.push_back(f.path());
            }
        }
    }
    std::sort(candidates.rbegin(), candidates.rend());  // newest SDK first
    for (auto& msiPath : candidates) {
        try {
            Handle db;
            if (MsiOpenDatabaseW(msiPath.wstring().c_str(), MSIDBOPEN_READONLY, db.put()) != ERROR_SUCCESS) continue;
            std::string fileKey;
            int seq = 0;
            {
                Handle view;
                MsiDatabaseOpenViewW(db.get(), L"SELECT `File`, `FileName`, `Sequence` FROM `File`", view.put());
                MsiViewExecute(view.get(), 0);
                for (;;) {
                    Handle rec;
                    if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
                    auto name = toLowerAscii(recordString(rec.get(), 2));
                    if (name == "darice.cub" || endsWith(name, "|darice.cub")) {
                        fileKey = recordString(rec.get(), 1);
                        seq = MsiRecordGetInteger(rec.get(), 3);
                    }
                }
            }
            if (fileKey.empty()) continue;
            std::string cabinet;
            {
                Handle view;
                MsiDatabaseOpenViewW(db.get(), L"SELECT `LastSequence`, `Cabinet` FROM `Media` ORDER BY `LastSequence`",
                                     view.put());
                MsiViewExecute(view.get(), 0);
                for (;;) {
                    Handle rec;
                    if (MsiViewFetch(view.get(), rec.put()) != ERROR_SUCCESS) break;
                    if (MsiRecordGetInteger(rec.get(), 1) >= seq) {
                        cabinet = recordString(rec.get(), 2);
                        break;
                    }
                }
            }
            if (cabinet.empty() || cabinet[0] == '#') continue;  // embedded cabinets are not expected here
            auto cabPath = msiPath.parent_path() / fs::u8path(cabinet);
            if (!fs::is_regular_file(cabPath, ec)) continue;
            fs::create_directories(cacheDir, ec);
            if (extractFromCabinet(cabPath.u8string(), fileKey, cached.u8string()) && fs::is_regular_file(cached, ec))
                return cached.u8string();
        } catch (const FatalError&) {
        }
    }
    diags.error("KOMPOU5002", "validate", "darice.cub (ICE rules) was not found",
                "Install the Windows SDK (it ships MsiVal2*.msi with darice.cub), or pass --cub <path>,\n"
                "or set the KOMPOU_CUB environment variable.");
    return {};
}

void iceToDiagnostics(const std::vector<IceMessage>& msgs, Diagnostics& diags) {
    for (auto& m : msgs) {
        if (m.type == 3) continue;  // informational
        Diagnostic d;
        d.severity = m.type == 2 ? Severity::Warning : Severity::Error;
        d.code = m.ice;
        if (!m.table.empty()) {
            d.where = "table " + m.table;
            if (!m.column.empty()) d.where += "." + m.column;
            if (!m.keys.empty()) d.where += " [" + join(m.keys, "/") + "]";
        }
        d.message = m.description;
        d.fix = iceHint(m.ice);
        if (d.fix.empty())
            d.fix = "See the Windows Installer reference for " + m.ice + (m.helpUrl.empty() ? "" : " (" + m.helpUrl + ")") + ".";
        diags.add(std::move(d));
    }
}

} // namespace kompou::msi
