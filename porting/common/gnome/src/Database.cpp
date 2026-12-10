// The gnome backend: <msi.h> / <msiquery.h> of the Win32 compatibility layer over libmsi (msitools), as the root uses
// them. The same contract as the rust backend's
// (porting/common/rust/src/Database.cpp):
//
// - Handles, records and the last error: porting/common/backend/Records.h (shared with the rust backend). libmsi's
//   records are only used at the boundary (a row read, a row inserted). Views, records and summary handles keep their
//   database alive, as msi.dll does.
// - SQL: the statements of porting/common/backend/Sql.h only (the same range on both backends); the text goes to
//   libmsi. SELECT reads the rows when the view is executed (a snapshot); stream fields are read on first use.
// - MSIMODIFY_INSERT through a SELECT view of every column becomes a parameterized INSERT (libmsi has no
//   MsiViewModify), with the stream fields loaded from their files.
// - Databases are opened read-only (MSIDBOPEN_READONLY) or created (MSIDBOPEN_CREATE); the other modes are only used
//   by msi/Validate.cpp, which porting replaces.
// - Errors: libmsi's GError message is kept as the last error (Records.h).
#include "Internal.h"
#include "Records.h"
#include "Sql.h"

#include <msiquery.h>

#include <libmsi.h>

#include <cstring>
#include <fstream>
#include <iterator>
#include <optional>
#include <string>
#include <string_view>
#include <utility>
#include <variant>
#include <vector>

namespace {

using namespace kompou_backend;
namespace sql = kompou_backend::sql;

struct GError_ {
    GError* e = nullptr;
    GError** put() { return &e; }
    ~GError_() {
        if (e) g_error_free(e);
    }
};

/// The Win32 error for libmsi's error (its codes are msi.dll's), or `fallback`.
UINT code(const GError* e, UINT fallback) {
    if (!e || e->domain != libmsi_result_error_quark()) return fallback;
    switch (e->code) {
    case LIBMSI_RESULT_ACCESS_DENIED: return ERROR_ACCESS_DENIED;
    case LIBMSI_RESULT_INVALID_HANDLE: return ERROR_INVALID_HANDLE;
    case LIBMSI_RESULT_NOT_ENOUGH_MEMORY:
    case LIBMSI_RESULT_OUTOFMEMORY: return ERROR_NOT_ENOUGH_MEMORY;
    case LIBMSI_RESULT_INVALID_DATA: return ERROR_INVALID_DATA;
    case LIBMSI_RESULT_INVALID_PARAMETER: return ERROR_INVALID_PARAMETER;
    case LIBMSI_RESULT_OPEN_FAILED: return ERROR_OPEN_FAILED;
    case LIBMSI_RESULT_CALL_NOT_IMPLEMENTED: return ERROR_CALL_NOT_IMPLEMENTED;
    case LIBMSI_RESULT_UNKNOWN_PROPERTY: return ERROR_UNKNOWN_PROPERTY;
    case LIBMSI_RESULT_BAD_QUERY_SYNTAX: return ERROR_BAD_QUERY_SYNTAX;
    case LIBMSI_RESULT_INVALID_TABLE: return ERROR_INVALID_TABLE;
    case LIBMSI_RESULT_DATATYPE_MISMATCH: return ERROR_DATATYPE_MISMATCH;
    case LIBMSI_RESULT_INVALID_DATATYPE: return ERROR_INVALID_DATATYPE;
    default: return fallback;
    }
}

/// Records libmsi's message and returns its Win32 error (or `fallback`).
UINT fail(const GError* e, UINT fallback, const std::string& what = {}) {
    std::string message = e ? e->message : "libmsi failed";
    setError(what.empty() ? message : what + ": " + message);
    return code(e, fallback);
}

template <class T>
struct Ref {  // a GObject reference
    T* p = nullptr;
    Ref() = default;
    explicit Ref(T* x) : p(x) {}
    Ref(Ref&& o) noexcept : p(std::exchange(o.p, nullptr)) {}
    Ref& operator=(Ref&& o) noexcept {
        std::swap(p, o.p);
        return *this;
    }
    ~Ref() {
        if (p) g_object_unref(p);
    }
    T* get() const { return p; }
};

std::string takeString(gchar* s) {
    std::string r = s ? s : "";
    g_free(s);
    return r;
}

// ---- objects --------------------------------------------------------------------------------------------------------

struct Database : Object {
    Ref<LibmsiDatabase> native;
    bool created = false;
};

/// A stream field of a row libmsi read: the row is kept until the data is read.
struct RowStream : StreamSource {
    Ref<LibmsiRecord> row;
    guint field = 0;
    std::string name;
    UINT read(std::vector<char>& out) override {
        GInputStream* in = libmsi_record_get_stream(row.get(), field);
        if (!in) return failWith(ERROR_FUNCTION_FAILED, "reading the stream " + name + ": libmsi has no stream");
        Ref<GInputStream> guard(in);
        out.clear();
        char buffer[65536];
        for (;;) {
            GError_ error;
            gssize n = g_input_stream_read(in, buffer, sizeof buffer, nullptr, error.put());
            if (n < 0) return fail(error.e, ERROR_FUNCTION_FAILED, "reading the stream " + name);
            if (n == 0) break;
            out.insert(out.end(), buffer, buffer + n);
        }
        return ERROR_SUCCESS;
    }
};

struct Column {
    std::string name;
    std::string type;  // "s72", "I2", "V0", ... (MSICOLINFO_TYPES)
    char kind() const { return char(type.empty() ? 's' : type[0] | 0x20); }  // 's', 'l', 'i' or 'v'
};

struct View : Object {
    std::shared_ptr<Database> db;
    std::string text;
    sql::Statement statement;
    std::vector<Column> columns;     // SELECT: the selected columns
    bool allColumns = false;         // SELECT: every column of the table, in table order
    bool executed = false;
    std::vector<std::vector<Field>> rows;
    size_t next = 0;
    std::optional<Ref<LibmsiQuery>> insert;  // MSIMODIFY_INSERT, prepared on first use
};

struct Summary : Object {
    std::shared_ptr<Database> db;
    Ref<LibmsiSummaryInfo> native;
    bool writable = false;
};

std::string quote(const std::string& identifier) { return "`" + identifier + "`"; }

/// The columns of a query (MSICOLINFO_NAMES and _TYPES).
std::optional<std::vector<Column>> columnsOf(LibmsiQuery* q, GError** error) {
    Ref<LibmsiRecord> names(libmsi_query_get_column_info(q, LIBMSI_COL_INFO_NAMES, error));
    if (!names.get()) return std::nullopt;
    Ref<LibmsiRecord> types(libmsi_query_get_column_info(q, LIBMSI_COL_INFO_TYPES, error));
    if (!types.get()) return std::nullopt;
    std::vector<Column> out;
    for (guint i = 1; i <= libmsi_record_get_field_count(names.get()); ++i)
        out.push_back({takeString(libmsi_record_get_string(names.get(), i)),
                       takeString(libmsi_record_get_string(types.get(), i))});
    return out;
}

/// The columns of a table, in table order.
std::optional<std::vector<Column>> tableColumns(LibmsiDatabase* db, const std::string& table, GError** error) {
    Ref<LibmsiQuery> q(libmsi_query_new(db, ("SELECT * FROM " + quote(table)).c_str(), error));
    if (!q.get()) return std::nullopt;
    return columnsOf(q.get(), error);
}

UINT execute(View& v) {
    if (auto* c = std::get_if<sql::Create>(&v.statement)) {
        for (auto& d : c->columns)
            if (d.temporary) return failWith(ERROR_FUNCTION_FAILED, "CREATE TABLE " + c->table + ": TEMPORARY columns are not supported");
        for (auto& k : c->keys) {
            bool found = false;
            for (auto& d : c->columns) found = found || d.name == k;
            if (!found) return failWith(ERROR_BAD_QUERY_SYNTAX, "CREATE TABLE " + c->table + ": unknown key column " + k);
        }
        GError_ error;
        Ref<LibmsiQuery> q(libmsi_query_new(v.db->native.get(), v.text.c_str(), error.put()));
        if (!q.get() || !libmsi_query_execute(q.get(), nullptr, error.put()))
            return fail(error.e, ERROR_FUNCTION_FAILED, "CREATE TABLE " + c->table);
        libmsi_query_close(q.get(), nullptr);
        v.executed = true;
        return ERROR_SUCCESS;
    }
    auto& s = std::get<sql::Select>(v.statement);
    GError_ error;
    Ref<LibmsiQuery> q(libmsi_query_new(v.db->native.get(), v.text.c_str(), error.put()));
    if (!q.get() || !libmsi_query_execute(q.get(), nullptr, error.put()))
        return fail(error.e, ERROR_FUNCTION_FAILED, "SELECT FROM " + s.table);
    v.rows.clear();
    v.next = 0;
    for (;;) {
        GError_ fetchError;
        Ref<LibmsiRecord> row(libmsi_query_fetch(q.get(), fetchError.put()));
        if (!row.get()) {
            if (fetchError.e) return fail(fetchError.e, ERROR_FUNCTION_FAILED, "SELECT FROM " + s.table);
            break;  // no more rows (libmsi sets no error then)
        }
        std::vector<Field> fields;
        for (size_t i = 0; i < v.columns.size(); ++i) {
            guint n = guint(i + 1);
            Field f;
            char kind = v.columns[i].kind();
            if (kind == 'v') {
                // A stream field: its name is the table's key, as msi.dll and the crate give it.
                if (!libmsi_record_is_null(row.get(), n)) {
                    auto source = std::make_shared<RowStream>();
                    source->row = Ref<LibmsiRecord>(LIBMSI_RECORD(g_object_ref(row.get())));
                    source->field = n;
                    source->name = s.table + "." + v.columns[i].name;
                    f.kind = Field::Kind::StreamDb;
                    f.text = source->name;
                    f.source = std::move(source);
                }
            } else if (!libmsi_record_is_null(row.get(), n)) {
                if (kind == 'i') {
                    f.kind = Field::Kind::Int;
                    f.integer = libmsi_record_get_int(row.get(), n);
                } else {
                    f.kind = Field::Kind::String;
                    f.text = takeString(libmsi_record_get_string(row.get(), n));
                    if (f.text.empty()) f.kind = Field::Kind::Null;
                }
            }
            fields.push_back(std::move(f));
        }
        v.rows.push_back(std::move(fields));
    }
    libmsi_query_close(q.get(), nullptr);
    v.executed = true;
    return ERROR_SUCCESS;
}

/// MSIMODIFY_INSERT through a SELECT view: every column of the table, in order (SELECT * or the full list).
UINT insert(View& v, Record& rec) {
    auto* s = std::get_if<sql::Select>(&v.statement);
    if (!s || !v.executed) return failWith(ERROR_FUNCTION_FAILED, "MsiViewModify: the view is not an executed SELECT");
    if (!v.allColumns)
        return failWith(ERROR_FUNCTION_FAILED, "MsiViewModify(INSERT) on " + s->table + ": the view must select every column, in table order");
    if (!v.insert) {
        std::string names, marks;
        for (auto& c : v.columns) {
            names += (names.empty() ? "" : ", ") + quote(c.name);
            marks += marks.empty() ? "?" : ", ?";
        }
        std::string text = "INSERT INTO " + quote(s->table) + " (" + names + ") VALUES (" + marks + ")";
        GError_ error;
        Ref<LibmsiQuery> q(libmsi_query_new(v.db->native.get(), text.c_str(), error.put()));
        if (!q.get()) return fail(error.e, ERROR_FUNCTION_FAILED, "insert into " + s->table);
        v.insert = std::move(q);
    }
    Ref<LibmsiRecord> row(libmsi_record_new(guint(v.columns.size())));
    for (size_t i = 0; i < v.columns.size(); ++i) {
        const Column& col = v.columns[i];
        guint n = guint(i + 1);
        if (i + 1 >= rec.fields.size()) continue;
        const Field& f = rec.fields[i + 1];
        char kind = col.kind();
        switch (f.kind) {
        case Field::Kind::Null: break;
        case Field::Kind::Int:
            if (kind == 'i') libmsi_record_set_int(row.get(), n, f.integer);
            else if (kind != 'v') libmsi_record_set_string(row.get(), n, std::to_string(f.integer).c_str());
            else return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": an integer in a binary column");
            break;
        case Field::Kind::String:
            if (kind == 'i') {
                int value = 0;
                if (!parseInt(f.text, value))
                    return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": '" + f.text + "' is not an integer");
                libmsi_record_set_int(row.get(), n, value);
            } else if (kind != 'v') {
                libmsi_record_set_string(row.get(), n, f.text.c_str());
            } else {
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": a string in a binary column");
            }
            break;
        case Field::Kind::StreamFile:
            if (kind != 'v')
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": a stream in a non-binary column");
            if (!libmsi_record_load_stream(row.get(), n, f.text.c_str()))
                return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": cannot read " + f.text);
            break;
        case Field::Kind::StreamDb:
            return failWith(ERROR_FUNCTION_FAILED, s->table + "." + col.name + ": copying a stream from a database is not supported");
        }
    }
    GError_ error;
    bool ok = libmsi_query_execute(v.insert->get(), row.get(), error.put());
    libmsi_query_close(v.insert->get(), nullptr);
    if (!ok) return fail(error.e, ERROR_FUNCTION_FAILED, "insert into " + s->table);
    return ERROR_SUCCESS;
}

} // namespace

namespace {

/// The code page of the summary's string properties: its PID_CODEPAGE, as msi.dll (and the rust backend) read and
/// write them. libmsi keeps a string as the bytes it is given and returns them as they are, so the conversion is
/// here (without it, a 932 package got UTF-8 summary strings: found by the cross test, porting/common/tests/cross).
/// As on the rust backend (the msi crate): 0 (language neutral) is windows-1252, and a summary without PID_CODEPAGE is
/// UTF-8 (the root always sets it first).
UINT summaryCodePage(LibmsiSummaryInfo* summary) {
    GError_ error;
    if (libmsi_summary_info_get_property_type(summary, LIBMSI_PROPERTY_CODEPAGE, error.put()) != LIBMSI_PROPERTY_TYPE_INT)
        return CP_UTF8;
    gint codePage = libmsi_summary_info_get_int(summary, LIBMSI_PROPERTY_CODEPAGE, error.put());
    return error.e || codePage <= 0 ? 1252 : UINT(codePage);
}

/// Wide text to the bytes of `codePage`: characters the code page lacks become '?' (no best fit: the layer has none).
std::optional<std::string> toCodePage(std::wstring_view text, UINT codePage) {
    if (codePage == CP_UTF8) return winapi::toUtf8(text);
    if (text.empty()) return std::string();
    int n = WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, text.data(), int(text.size()), nullptr, 0, nullptr, nullptr);
    if (n <= 0) return std::nullopt;
    std::string bytes(size_t(n), '\0');
    WideCharToMultiByte(codePage, WC_NO_BEST_FIT_CHARS, text.data(), int(text.size()), bytes.data(), n, nullptr, nullptr);
    return bytes;
}

std::optional<std::wstring> fromCodePage(std::string_view bytes, UINT codePage) {
    if (codePage == CP_UTF8) return winapi::toWide(bytes);
    if (bytes.empty()) return std::wstring();
    int n = MultiByteToWideChar(codePage, 0, bytes.data(), int(bytes.size()), nullptr, 0);
    if (n <= 0) return std::nullopt;
    std::wstring text(size_t(n), L'\0');
    MultiByteToWideChar(codePage, 0, bytes.data(), int(bytes.size()), text.data(), n);
    return text;
}

} // namespace

extern "C" {

// ---- databases -------------------------------------------------------------------------------------------------------

UINT WINAPI MsiOpenDatabaseW(LPCWSTR databasePath, LPCWSTR persist, MSIHANDLE* database) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!databasePath || !database) return ERROR_INVALID_PARAMETER;
    *database = 0;
    guint flags;
    if (persist == MSIDBOPEN_READONLY) flags = LIBMSI_DB_FLAGS_READONLY;
    else if (persist == MSIDBOPEN_CREATE) flags = LIBMSI_DB_FLAGS_CREATE;
    else return failWith(ERROR_INVALID_PARAMETER, "MsiOpenDatabase: only MSIDBOPEN_READONLY and MSIDBOPEN_CREATE are supported on " KOMPOU_PORTING_OS);
    std::string path = utf8(databasePath);
    GError_ error;
    Ref<LibmsiDatabase> native(libmsi_database_new(path.c_str(), flags, nullptr, error.put()));
    if (!native.get())
        return fail(error.e, flags == LIBMSI_DB_FLAGS_CREATE ? ERROR_CREATE_FAILED : ERROR_OPEN_FAILED, path);
    auto db = std::make_shared<Database>();
    db->native = std::move(native);
    db->created = flags == LIBMSI_DB_FLAGS_CREATE;
    *database = add(db);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiDatabaseCommit(MSIHANDLE database) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    if (!db->created) return ERROR_SUCCESS;  // read-only: nothing to commit
    GError_ error;
    return libmsi_database_commit(db->native.get(), error.put()) ? ERROR_SUCCESS
                                                                  : fail(error.e, ERROR_FUNCTION_FAILED, "commit");
}

// Only the _ForceCodepage table (Writer.cpp sets the database code page with it), as on the rust backend.
UINT WINAPI MsiDatabaseImportW(MSIHANDLE database, LPCWSTR folderPath, LPCWSTR fileName) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    if (!folderPath || !fileName) return ERROR_INVALID_PARAMETER;
    std::string name = utf8(fileName);
    if (name != "_ForceCodepage.idt")
        return failWith(ERROR_CALL_NOT_IMPLEMENTED, "MsiDatabaseImport: only _ForceCodepage.idt is supported on " KOMPOU_PORTING_OS);
    std::string path = utf8(folderPath) + "/" + name;
    std::ifstream in(path, std::ios::binary);
    if (!in) return failWith(ERROR_OPEN_FAILED, "cannot read " + path);
    // Two empty lines, then "<code page>\t_ForceCodepage" (libmsi reads the same file; checked here as on the rust
    // backend, so that both answer a malformed file alike).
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
    GError_ error;
    return libmsi_database_import(db->native.get(), path.c_str(), error.put())
               ? ERROR_SUCCESS
               : fail(error.e, ERROR_FUNCTION_FAILED, "code page " + std::to_string(codepage));
}

UINT WINAPI MsiDatabaseGetPrimaryKeysW(MSIHANDLE database, LPCWSTR tableName, MSIHANDLE* record) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    if (!record || !tableName) return ERROR_INVALID_PARAMETER;
    *record = 0;
    auto db = get<Database>(database);
    if (!db) return ERROR_INVALID_HANDLE;
    std::string table = utf8(tableName);
    GError_ error;
    LibmsiRecord* found = libmsi_database_get_primary_keys(db->native.get(), table.c_str(), error.put());
    // On an error, libmsi 0.106 returns an uninitialized pointer (deps/patches/0006 fixes it): the error decides.
    if (error.e || !found) return fail(error.e, ERROR_INVALID_TABLE, table);
    Ref<LibmsiRecord> keys(found);
    guint count = libmsi_record_get_field_count(keys.get());
    auto r = newRecord(count);
    r->fields[0].kind = Field::Kind::String;
    r->fields[0].text = table;
    for (guint i = 1; i <= count; ++i) {
        r->fields[i].kind = Field::Kind::String;
        r->fields[i].text = takeString(libmsi_record_get_string(keys.get(), i));
    }
    *record = add(r);
    return ERROR_SUCCESS;
}

MSICONDITION WINAPI MsiDatabaseIsTablePersistentW(MSIHANDLE database, LPCWSTR tableName) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    auto db = get<Database>(database);
    if (!db || !tableName) return MSICONDITION_ERROR;
    // The tables of a database file are all persistent (kompou creates no temporary tables), as on the rust backend.
    GError_ error;
    return tableColumns(db->native.get(), utf8(tableName), error.put()) ? MSICONDITION_TRUE : MSICONDITION_NONE;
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
    std::string syntaxError;
    auto statement = sql::parse(text, syntaxError);
    if (!statement) return failWith(ERROR_BAD_QUERY_SYNTAX, "'" + text + "': " + syntaxError);
    auto v = std::make_shared<View>();
    v->db = db;
    v->text = text;
    v->statement = std::move(*statement);
    if (auto* s = std::get_if<sql::Select>(&v->statement)) {
        GError_ error;
        auto all = tableColumns(db->native.get(), s->table, error.put());
        if (!all) return fail(error.e, ERROR_BAD_QUERY_SYNTAX, "'" + text + "'");
        if (s->all) {
            v->columns = *all;
        } else {
            for (auto& name : s->columns) {
                size_t i = 0;
                while (i < all->size() && (*all)[i].name != name) ++i;
                if (i == all->size()) return failWith(ERROR_BAD_QUERY_SYNTAX, "'" + text + "': no column " + name);
                v->columns.push_back((*all)[i]);
            }
        }
        v->allColumns = v->columns.size() == all->size();
        for (size_t i = 0; v->allColumns && i < all->size(); ++i) v->allColumns = v->columns[i].name == (*all)[i].name;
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
    auto r = newRecord(v->columns.size());
    for (size_t i = 0; i < v->columns.size(); ++i) {
        r->fields[i + 1].kind = Field::Kind::String;
        r->fields[i + 1].text = info == MSICOLINFO_NAMES ? v->columns[i].name : v->columns[i].type;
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
    GError_ error;
    s->native = Ref<LibmsiSummaryInfo>(libmsi_summary_info_new(db->native.get(), s->writable ? updateCount : 0, error.put()));
    if (!s->native.get()) return fail(error.e, ERROR_FUNCTION_FAILED, "summary information");
    *summaryInfo = add(s);
    return ERROR_SUCCESS;
}

UINT WINAPI MsiSummaryInfoGetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT* dataType, INT* intValue,
                                       FILETIME* fileTimeValue, LPWSTR stringValue, LPDWORD stringValueLength) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    if (property > LIBMSI_PROPERTY_SECURITY) return failWith(ERROR_UNKNOWN_PROPERTY, "summary property " + std::to_string(property));
    auto prop = LibmsiProperty(property);
    GError_ error;
    LibmsiPropertyType type = libmsi_summary_info_get_property_type(s->native.get(), prop, error.put());
    if (error.e) return fail(error.e, ERROR_FUNCTION_FAILED, "summary property " + std::to_string(property));
    switch (type) {
    case LIBMSI_PROPERTY_TYPE_INT: {
        // PID_CODEPAGE is a VT_I2; the other integers (page count, word count, security) are VT_I4.
        if (dataType) *dataType = property == LIBMSI_PROPERTY_CODEPAGE ? VT_I2 : VT_I4;
        gint value = libmsi_summary_info_get_int(s->native.get(), prop, error.put());
        if (error.e) return fail(error.e, ERROR_FUNCTION_FAILED);
        if (intValue) *intValue = value;
        return ERROR_SUCCESS;
    }
    case LIBMSI_PROPERTY_TYPE_FILETIME: {
        if (dataType) *dataType = VT_FILETIME;
        guint64 value = libmsi_summary_info_get_filetime(s->native.get(), prop, error.put());
        if (error.e) return fail(error.e, ERROR_FUNCTION_FAILED);
        if (fileTimeValue) {
            fileTimeValue->dwLowDateTime = DWORD(value & 0xFFFFFFFFu);
            fileTimeValue->dwHighDateTime = DWORD(value >> 32);
        }
        return ERROR_SUCCESS;
    }
    case LIBMSI_PROPERTY_TYPE_STRING: {
        if (dataType) *dataType = VT_LPSTR;
        const gchar* value = libmsi_summary_info_get_string(s->native.get(), prop, error.put());
        if (error.e) return fail(error.e, ERROR_FUNCTION_FAILED);
        UINT codePage = summaryCodePage(s->native.get());
        auto text = fromCodePage(value ? value : "", codePage);
        if (!text)
            return failWith(ERROR_FUNCTION_FAILED, "summary property " + std::to_string(property) + ": not text of code page " + std::to_string(codePage));
        return copyString(winapi::toUtf8(*text), stringValue, stringValueLength);
    }
    default:
        if (dataType) *dataType = VT_EMPTY;
        return ERROR_SUCCESS;
    }
}

UINT WINAPI MsiSummaryInfoSetPropertyW(MSIHANDLE summaryInfo, UINT property, UINT dataType, INT intValue,
                                       FILETIME* fileTimeValue, LPCWSTR stringValue) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    if (!s->writable) return failWith(ERROR_FUNCTION_FAILED, "the summary information is read-only");
    if (property > LIBMSI_PROPERTY_SECURITY) return failWith(ERROR_UNKNOWN_PROPERTY, "summary property " + std::to_string(property));
    auto prop = LibmsiProperty(property);
    GError_ error;
    gboolean ok;
    switch (dataType) {
    case VT_I2:
    case VT_I4: ok = libmsi_summary_info_set_int(s->native.get(), prop, intValue, error.put()); break;
    case VT_FILETIME:
        if (!fileTimeValue) return ERROR_INVALID_PARAMETER;
        ok = libmsi_summary_info_set_filetime(
            s->native.get(), prop, (guint64(fileTimeValue->dwHighDateTime) << 32) | fileTimeValue->dwLowDateTime, error.put());
        break;
    case VT_LPSTR:
        if (!stringValue) return ERROR_INVALID_PARAMETER;
    {
        UINT codePage = summaryCodePage(s->native.get());
        auto bytes = toCodePage(stringValue, codePage);
        if (!bytes)
            return failWith(ERROR_FUNCTION_FAILED, "summary property " + std::to_string(property) + ": cannot convert to code page " + std::to_string(codePage));
        ok = libmsi_summary_info_set_string(s->native.get(), prop, bytes->c_str(), error.put());
        break;
    }
    default: return ERROR_DATATYPE_MISMATCH;
    }
    return ok ? ERROR_SUCCESS : fail(error.e, ERROR_FUNCTION_FAILED, "summary property " + std::to_string(property));
}

UINT WINAPI MsiSummaryInfoPersist(MSIHANDLE summaryInfo) {
    std::lock_guard<std::recursive_mutex> guard(lock());
    clearError();
    auto s = get<Summary>(summaryInfo);
    if (!s) return ERROR_INVALID_HANDLE;
    if (!s->writable) return ERROR_FUNCTION_FAILED;
    GError_ error;
    return libmsi_summary_info_persist(s->native.get(), error.put()) ? ERROR_SUCCESS
                                                                     : fail(error.e, ERROR_FUNCTION_FAILED, "persist the summary information");
}

} // extern "C"
