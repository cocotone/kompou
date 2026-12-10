// The rust backend: <msi.h> / <msiquery.h> of the Win32 compatibility layer over kompou-native (the msi crate), as
// the root uses them.
//
// - Handles, records and the last error: porting/common/backend/Records.h (shared with the gnome backend). Views,
//   records and summary handles keep their database alive, as msi.dll does.
// - SQL: porting/common/backend/Sql.h. CREATE TABLE runs when the view is executed; SELECT reads the rows then (a
//   snapshot).
// - Databases are opened read-only (MSIDBOPEN_READONLY) or created (MSIDBOPEN_CREATE); the other modes are only used
//   by msi/Validate.cpp, which porting replaces.
// - Errors: the wrapper's message is kept as the last error (Records.h).
// - All calls are serialized by the lock of Records.h: the crate's objects are not thread-safe.
#include "Internal.h"
#include "Native.h"
#include "Records.h"
#include "Sql.h"

#include <msiquery.h>

#include <algorithm>
#include <cstdlib>
#include <cstring>
#include <fstream>
#include <iterator>
#include <map>
#include <memory>
#include <mutex>
#include <optional>
#include <sstream>
#include <string>
#include <utility>
#include <variant>
#include <vector>

namespace {

namespace Native = kompou_rust::Native;
namespace sql = kompou_backend::sql;

using namespace kompou_backend;

/// Records the wrapper's message for a failed call and returns `code` (a Win32 error).
UINT fail(int32_t status, UINT code, const std::string& what = {}) {
    std::string message = kompoun_last_error();
    setError(what.empty() ? message : what + ": " + message);
    (void)status;
    return code;
}

// ---- objects --------------------------------------------------------------------------------------------------------

struct Database : Object {
    kompoun_db* native = nullptr;
    bool created = false;
    ~Database() override { kompoun_db_close(native); }
};

/// A stream of a database, read through the wrapper.
struct NativeStream : StreamSource {
    std::shared_ptr<Database> db;
    std::string name;
    UINT read(std::vector<char>& out) override {
        uint8_t* data = nullptr;
        size_t length = 0;
        int32_t st = kompoun_db_read_stream(db->native, name.c_str(), &data, &length);
        if (st != KOMPOUN_OK) return fail(st, ERROR_FUNCTION_FAILED, "reading the stream " + name);
        out.assign(reinterpret_cast<char*>(data), reinterpret_cast<char*>(data) + length);
        kompoun_free_bytes(data, length);
        return ERROR_SUCCESS;
    }
};

struct ColumnInfo {
    std::string name;
    int32_t type = KOMPOUN_COL_STRING;
    int32_t width = 0;
    bool nullable = false;
    bool localizable = false;
    bool key = false;

    std::string typeString() const {
        char letter = 's';
        switch (type) {
        case KOMPOUN_COL_STRING: letter = localizable ? 'l' : 's'; break;
        case KOMPOUN_COL_INT16:
        case KOMPOUN_COL_INT32: letter = 'i'; break;
        case KOMPOUN_COL_BINARY: letter = 'v'; break;
        }
        if (nullable) letter = char(letter - 'a' + 'A');
        int w = type == KOMPOUN_COL_INT16 ? 2 : type == KOMPOUN_COL_INT32 ? 4 : type == KOMPOUN_COL_BINARY ? 0 : width;
        return std::string(1, letter) + std::to_string(w);
    }
};

struct View : Object {
    std::shared_ptr<Database> db;
    sql::Statement statement;
    std::vector<ColumnInfo> tableColumns;    // SELECT: every column of the table
    std::vector<size_t> selected;            // SELECT: indexes into tableColumns
    bool executed = false;
    std::vector<std::vector<Field>> rows;    // SELECT: after execution, the selected columns
    size_t next = 0;
};

struct Summary : Object {
    std::shared_ptr<Database> db;
    bool writable = false;
};

/// The columns of a table (or a special one), from the wrapper.
std::optional<std::vector<ColumnInfo>> tableColumns(kompoun_db* db, const std::string& table, int32_t& status) {
    kompoun_rows* rows = nullptr;
    status = kompoun_db_select(db, table.c_str(), 0, &rows);
    if (status != KOMPOUN_OK) return std::nullopt;
    Native::Rows guard(rows);
    std::vector<ColumnInfo> out;
    for (size_t i = 0; i < kompoun_rows_column_count(rows); ++i) {
        kompoun_column c{};
        kompoun_rows_column(rows, i, &c);
        out.push_back({c.name, c.type, c.width, c.nullable != 0, c.localizable != 0, c.primary_key != 0});
    }
    return out;
}

UINT execute(View& v) {
    if (auto* c = std::get_if<sql::Create>(&v.statement)) {
        std::vector<kompoun_column> cols;
        for (auto& d : c->columns) {
            if (d.temporary) return failWith(ERROR_FUNCTION_FAILED, "CREATE TABLE " + c->table + ": TEMPORARY columns are not supported");
            kompoun_column col{};
            col.name = d.name.c_str();
            col.type = d.type == sql::Type::Short ? KOMPOUN_COL_INT16
                       : d.type == sql::Type::Long ? KOMPOUN_COL_INT32
                       : d.type == sql::Type::Object ? KOMPOUN_COL_BINARY
                                                     : KOMPOUN_COL_STRING;
            col.width = d.width;
            col.nullable = !d.notNull;
            col.localizable = d.localizable;
            for (auto& k : c->keys) col.primary_key = col.primary_key || k == d.name;
            cols.push_back(col);
        }
        for (auto& k : c->keys) {
            bool found = false;
            for (auto& d : c->columns) found = found || d.name == k;
            if (!found) return failWith(ERROR_BAD_QUERY_SYNTAX, "CREATE TABLE " + c->table + ": unknown key column " + k);
        }
        int32_t s = kompoun_db_create_table(v.db->native, c->table.c_str(), cols.data(), cols.size());
        if (s != KOMPOUN_OK) return fail(s, ERROR_FUNCTION_FAILED, "CREATE TABLE " + c->table);
        v.executed = true;
        return ERROR_SUCCESS;
    }
    auto& s = std::get<sql::Select>(v.statement);
    kompoun_rows* rows = nullptr;
    int32_t st = kompoun_db_select(v.db->native, s.table.c_str(), 1, &rows);
    if (st != KOMPOUN_OK) return fail(st, ERROR_FUNCTION_FAILED, "SELECT FROM " + s.table);
    Native::Rows guard(rows);
    v.rows.clear();
    v.next = 0;
    size_t count = kompoun_rows_count(rows);
    v.rows.reserve(count);
    for (size_t r = 0; r < count; ++r) {
        std::vector<Field> fields;
        for (size_t c : v.selected) {
            kompoun_cell cell{};
            kompoun_rows_cell(rows, r, c, &cell);
            Field f;
            switch (cell.kind) {
            case KOMPOUN_CELL_INT: f.kind = Field::Kind::Int; f.integer = cell.integer; break;
            case KOMPOUN_CELL_STRING: f.kind = Field::Kind::String; f.text = cell.text; break;
            case KOMPOUN_CELL_STREAM: {
                f.kind = Field::Kind::StreamDb;
                f.text = cell.text;
                auto source = std::make_shared<NativeStream>();
                source->db = v.db;
                source->name = cell.text;
                f.source = std::move(source);
                break;
            }
            default: break;
            }
            fields.push_back(std::move(f));
        }
        v.rows.push_back(std::move(fields));
    }
    v.executed = true;
    return ERROR_SUCCESS;
}

/// MSIMODIFY_INSERT through a SELECT view: every column of the table, in order (SELECT * or the full list).
UINT insert(View& v, Record& rec) {
    auto* s = std::get_if<sql::Select>(&v.statement);
    if (!s || !v.executed) return failWith(ERROR_FUNCTION_FAILED, "MsiViewModify: the view is not an executed SELECT");
    if (v.selected.size() != v.tableColumns.size())
        return failWith(ERROR_FUNCTION_FAILED, "MsiViewModify(INSERT) on " + s->table + ": the view must select every column");
    for (size_t i = 0; i < v.selected.size(); ++i)
        if (v.selected[i] != i)
            return failWith(ERROR_FUNCTION_FAILED, "MsiViewModify(INSERT) on " + s->table + ": the columns must be in table order");
    std::vector<std::string> texts(v.tableColumns.size());
    std::vector<kompoun_cell> cells(v.tableColumns.size());
    for (size_t i = 0; i < v.tableColumns.size(); ++i) {
        const auto& col = v.tableColumns[i];
        kompoun_cell& cell = cells[i];
        cell.kind = KOMPOUN_CELL_NULL;
        if (i + 1 >= rec.fields.size()) continue;
        const Field& f = rec.fields[i + 1];
        bool isInt = col.type == KOMPOUN_COL_INT16 || col.type == KOMPOUN_COL_INT32;
        switch (f.kind) {
        case Field::Kind::Null: break;
        case Field::Kind::Int:
            if (isInt) {
                cell.kind = KOMPOUN_CELL_INT;
                cell.integer = f.integer;
            } else if (col.type == KOMPOUN_COL_STRING) {
                texts[i] = std::to_string(f.integer);
                cell.kind = KOMPOUN_CELL_STRING;
                cell.text = texts[i].c_str();
            } else {
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": an integer in a binary column");
            }
            break;
        case Field::Kind::String:
            if (isInt) {
                int value = 0;
                if (!parseInt(f.text, value))
                    return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": '" + f.text + "' is not an integer");
                cell.kind = KOMPOUN_CELL_INT;
                cell.integer = value;
            } else if (col.type == KOMPOUN_COL_STRING) {
                cell.kind = KOMPOUN_CELL_STRING;
                cell.text = f.text.c_str();
            } else {
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": a string in a binary column");
            }
            break;
        case Field::Kind::StreamFile:
            if (col.type != KOMPOUN_COL_BINARY)
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": a stream in a non-binary column");
            cell.kind = KOMPOUN_CELL_STREAM;
            cell.text = f.text.c_str();
            break;
        case Field::Kind::StreamDb:
            return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": copying a stream from a database is not supported");
        }
    }
    int32_t st = kompoun_db_insert(v.db->native, s->table.c_str(), cells.data(), cells.size());
    if (st != KOMPOUN_OK) return fail(st, ERROR_FUNCTION_FAILED, "insert into " + s->table);
    return ERROR_SUCCESS;
}

} // namespace

extern "C" {

// ---- databases -------------------------------------------------------------------------------------------------------

UINT WINAPI MsiOpenDatabaseW(LPCWSTR databasePath, LPCWSTR persist, MSIHANDLE* database) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!databasePath || !database) return ERROR_INVALID_PARAMETER;
    *database = 0;
    int32_t mode;
    if (persist == MSIDBOPEN_READONLY) mode = KOMPOUN_OPEN_READ;
    else if (persist == MSIDBOPEN_CREATE) mode = KOMPOUN_OPEN_CREATE;
    else return failWith(ERROR_INVALID_PARAMETER, "MsiOpenDatabase: only MSIDBOPEN_READONLY and MSIDBOPEN_CREATE are supported on " KOMPOU_PORTING_OS);
    kompoun_db* native = nullptr;
    int32_t st = kompoun_db_open(utf8(databasePath).c_str(), mode, &native);
    if (st != KOMPOUN_OK) return fail(st, mode == KOMPOUN_OPEN_CREATE ? ERROR_CREATE_FAILED : ERROR_OPEN_FAILED);
    auto db = std::make_shared<Database>();
    db->native = native;
    db->created = mode == KOMPOUN_OPEN_CREATE;
    *database = add(db);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiDatabaseCommit(MSIHANDLE database) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    if (!db->created) return ERROR_SUCCESS;  // read-only: nothing to commit
    int32_t st = kompoun_db_commit(db->native);
    return st == KOMPOUN_OK ? ERROR_SUCCESS : fail(st, ERROR_FUNCTION_FAILED, "commit");
}

// Only the _ForceCodepage table (Writer.cpp sets the database code page with it).
UINT WINAPI MsiDatabaseImportW(MSIHANDLE database, LPCWSTR folderPath, LPCWSTR fileName) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    if (!folderPath || !fileName) return ERROR_INVALID_PARAMETER;
    std::string name = utf8(fileName);
    if (name != "_ForceCodepage.idt")
        return failWith(ERROR_CALL_NOT_IMPLEMENTED, "MsiDatabaseImport: only _ForceCodepage.idt is supported on " KOMPOU_PORTING_OS);
    std::string folder = utf8(folderPath);
    std::ifstream in(folder + "/" + name, std::ios::binary);
    if (!in) return failWith(ERROR_OPEN_FAILED, "cannot read " + folder + "/" + name);
    // Two empty lines, then "<code page>\t_ForceCodepage".
    std::string text((std::istreambuf_iterator<char>(in)), std::istreambuf_iterator<char>());
    std::vector<std::string> lines;
    std::string line;
    for (char c : text) {
        if (c == '\n') {
            if (!line.empty() && line.back() == '\r') line.pop_back();
            lines.push_back(line);
            line.clear();
        } else {
            line += c;
        }
    }
    if (!line.empty()) lines.push_back(line);
    int codepage = 0;
    if (lines.size() < 3 || !lines[0].empty() || !lines[1].empty() || lines[2].find('\t') == std::string::npos ||
        lines[2].substr(lines[2].find('\t') + 1) != "_ForceCodepage" ||
        !parseInt(lines[2].substr(0, lines[2].find('\t')), codepage))
        return failWith(ERROR_INVALID_DATA, "MsiDatabaseImport: " + name + " is not a _ForceCodepage table");
    int32_t st = kompoun_db_set_codepage(db->native, codepage);
    return st == KOMPOUN_OK ? ERROR_SUCCESS : fail(st, ERROR_FUNCTION_FAILED);
}

UINT WINAPI MsiDatabaseGetPrimaryKeysW(MSIHANDLE database, LPCWSTR tableName, MSIHANDLE* record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!record || !tableName) return ERROR_INVALID_PARAMETER;
    *record = 0;
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    std::string table = utf8(tableName);
    int32_t st = KOMPOUN_OK;
    auto cols = tableColumns(db->native, table, st);
    if (!cols) return fail(st, ERROR_INVALID_TABLE);
    std::vector<std::string> keys;
    for (auto& c : *cols)
        if (c.key) keys.push_back(c.name);
    auto r = newRecord(keys.size());
    r->fields[0].kind = Field::Kind::String;
    r->fields[0].text = table;
    for (size_t i = 0; i < keys.size(); ++i) {
        r->fields[i + 1].kind = Field::Kind::String;
        r->fields[i + 1].text = keys[i];
    }
    *record = add(r);
    return ERROR_SUCCESS;
}

MSICONDITION WINAPI MsiDatabaseIsTablePersistentW(MSIHANDLE database, LPCWSTR tableName) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto db = get<Database>(database);
    if (!db || !tableName) return MSICONDITION_ERROR;
    int32_t st = KOMPOUN_OK;
    // The tables of a database file are all persistent (the backend has no temporary tables).
    return tableColumns(db->native, utf8(tableName), st) ? MSICONDITION_TRUE : MSICONDITION_NONE;
}

// ---- views -----------------------------------------------------------------------------------------------------------

UINT WINAPI MsiDatabaseOpenViewW(MSIHANDLE database, LPCWSTR query, MSIHANDLE* view) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!query || !view) return ERROR_INVALID_PARAMETER;
    *view = 0;
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    std::string text = utf8(query);
    std::string error;
    auto statement = sql::parse(text, error);
    if (!statement) return failWith(ERROR_BAD_QUERY_SYNTAX, "'" + text + "': " + error);
    auto v = std::make_shared<View>();
    v->db = db;
    v->statement = std::move(*statement);
    if (auto* s = std::get_if<sql::Select>(&v->statement)) {
        int32_t st = KOMPOUN_OK;
        auto cols = tableColumns(db->native, s->table, st);
        if (!cols) return fail(st, ERROR_BAD_QUERY_SYNTAX, "'" + text + "'");
        v->tableColumns = *cols;
        if (s->all) {
            for (size_t i = 0; i < cols->size(); ++i) v->selected.push_back(i);
        } else {
            for (auto& name : s->columns) {
                size_t i = 0;
                while (i < cols->size() && (*cols)[i].name != name) ++i;
                if (i == cols->size()) return failWith(ERROR_BAD_QUERY_SYNTAX, "'" + text + "': no column " + name);
                v->selected.push_back(i);
            }
        }
    }
    *view = add(v);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiViewExecute(MSIHANDLE view, MSIHANDLE record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto v = get<View>(view);
    if (!v) return ERROR_INVALID_HANDLE;
    if (record != 0) return failWith(ERROR_INVALID_PARAMETER, "MsiViewExecute: parameters (?) are not supported on " KOMPOU_PORTING_OS);
    return execute(*v);
}

UINT WINAPI MsiViewFetch(MSIHANDLE view, MSIHANDLE* record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (!record) return ERROR_INVALID_PARAMETER;
    *record = 0;
    auto v = get<View>(view);
    if (!v) return ERROR_INVALID_HANDLE;
    if (!v->executed || !std::holds_alternative<sql::Select>(v->statement)) return ERROR_FUNCTION_FAILED;
    if (v->next >= v->rows.size()) return ERROR_NO_MORE_ITEMS;
    auto r = std::make_shared<Record>();
    r->fields.resize(1);
    for (auto& f : v->rows[v->next]) r->fields.push_back(f);
    ++v->next;
    *record = add(r);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiViewModify(MSIHANDLE view, MSIMODIFY mode, MSIHANDLE record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto v = get<View>(view);
    auto r = get<Record>(record);
    if (!v || !r) return ERROR_INVALID_HANDLE;
    if (mode != MSIMODIFY_INSERT)
        return failWith(ERROR_CALL_NOT_IMPLEMENTED, "MsiViewModify: only MSIMODIFY_INSERT is supported on " KOMPOU_PORTING_OS);
    return insert(*v, *r);
}

UINT WINAPI MsiViewGetColumnInfo(MSIHANDLE view, MSICOLINFO info, MSIHANDLE* record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    if (!record) return ERROR_INVALID_PARAMETER;
    *record = 0;
    auto v = get<View>(view);
    if (!v) return ERROR_INVALID_HANDLE;
    if (!std::holds_alternative<sql::Select>(v->statement)) return ERROR_FUNCTION_FAILED;
    if (info != MSICOLINFO_NAMES && info != MSICOLINFO_TYPES) return ERROR_INVALID_PARAMETER;
    auto r = newRecord(v->selected.size());
    for (size_t i = 0; i < v->selected.size(); ++i) {
        const auto& c = v->tableColumns[v->selected[i]];
        r->fields[i + 1].kind = Field::Kind::String;
        r->fields[i + 1].text = info == MSICOLINFO_NAMES ? c.name : c.typeString();
    }
    *record = add(r);
    return ERROR_SUCCESS;
}

// ---- summary information ---------------------------------------------------------------------------------------------

UINT WINAPI MsiGetSummaryInformationW(MSIHANDLE database, LPCWSTR databasePath, UINT updateCount, MSIHANDLE* summaryInfo) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!summaryInfo) return ERROR_INVALID_PARAMETER;
    *summaryInfo = 0;
    auto db = get<Database>(database);
    if (!db) {
        if (databasePath) return failWith(ERROR_INVALID_PARAMETER, "MsiGetSummaryInformation: a database handle is needed on " KOMPOU_PORTING_OS);
        return ERROR_INVALID_HANDLE;
    }
    auto s = std::make_shared<Summary>();
    s->db = db;
    s->writable = updateCount > 0 && db->created;
    *summaryInfo = add(s);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiSummaryInfoGetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT* dataType, INT* intValue,
                                       FILETIME* fileTimeValue, LPWSTR stringValue, LPDWORD stringValueLength) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    kompoun_property p{};
    int32_t st = kompoun_summary_get(s->db->native, property, &p);
    if (st == KOMPOUN_UNSUPPORTED) return fail(st, ERROR_UNKNOWN_PROPERTY);
    if (st != KOMPOUN_OK) return fail(st, ERROR_FUNCTION_FAILED);
    std::string text;
    if (p.text) {
        text.assign(reinterpret_cast<const char*>(p.text), p.text_length);
        kompoun_free_bytes(p.text, p.text_length);
    }
    if (dataType) *dataType = UINT(p.type);
    switch (p.type) {
    case KOMPOUN_VT_I2:
    case KOMPOUN_VT_I4:
        if (intValue) *intValue = p.integer;
        break;
    case KOMPOUN_VT_FILETIME:
        if (fileTimeValue) {
            fileTimeValue->dwLowDateTime = DWORD(p.filetime & 0xFFFFFFFFu);
            fileTimeValue->dwHighDateTime = DWORD(p.filetime >> 32);
        }
        break;
    case KOMPOUN_VT_LPSTR: return copyString(text, stringValue, stringValueLength);
    default: break;
    }
    return ERROR_SUCCESS;
}

UINT WINAPI MsiSummaryInfoSetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT dataType, INT intValue,
                                       FILETIME* fileTimeValue, LPCWSTR stringValue) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    if (!s->writable) return failWith(ERROR_FUNCTION_FAILED, "the summary information is read-only");
    kompoun_property p{};
    p.type = int32_t(dataType);
    std::string text;
    switch (dataType) {
    case VT_I2:
    case VT_I4: p.integer = intValue; break;
    case VT_FILETIME:
        if (!fileTimeValue) return ERROR_INVALID_PARAMETER;
        p.filetime = (uint64_t(fileTimeValue->dwHighDateTime) << 32) | fileTimeValue->dwLowDateTime;
        break;
    case VT_LPSTR:
        if (!stringValue) return ERROR_INVALID_PARAMETER;
        text = winapi::toUtf8(stringValue);
        p.text = reinterpret_cast<uint8_t*>(text.data());
        p.text_length = text.size();
        break;
    default: return ERROR_DATATYPE_MISMATCH;
    }
    int32_t st = kompoun_summary_set(s->db->native, property, &p);
    if (st == KOMPOUN_UNSUPPORTED) return fail(st, ERROR_UNKNOWN_PROPERTY);
    if (st == KOMPOUN_INVALID) return fail(st, ERROR_DATATYPE_MISMATCH);
    return st == KOMPOUN_OK ? ERROR_SUCCESS : fail(st, ERROR_FUNCTION_FAILED);
}

// The crate writes the summary information with the database (MsiDatabaseCommit).
UINT WINAPI MsiSummaryInfoPersist(MSIHANDLE summaryInfo) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    return s->writable ? ERROR_SUCCESS : ERROR_FUNCTION_FAILED;
}

} // extern "C"
