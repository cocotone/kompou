/* The C ABI of kompou-native, the wrapper crate of the rust backend.
 *
 * porting/common/rust/src implements the Win32 compatibility layer's msi.h / msiquery.h, fci.h / fdi.h and the code
 * page conversion on top of these functions. Written by hand (the functions are few); src/lib.rs is the other side.
 *
 * - Strings are UTF-8. `const char*` arguments are NUL-terminated; byte buffers come with a length.
 * - Every function that can fail returns KOMPOUN_OK or one of the other KOMPOUN_* status codes. kompoun_last_error() then
 *   gives the message (per thread; valid until the next call on that thread).
 * - Nothing panics across the boundary: a panic inside the crate is caught and returned as KOMPOUN_PANIC. A database
 *   that panicked is unusable afterwards (every call fails).
 * - Buffers the crate allocates for the caller (uint8_t** out parameters) are released with kompoun_free_bytes.
 * - The functions are not thread-safe for one object; the C++ side serializes the calls on a database.
 */
#pragma once

#include <stddef.h>
#include <stdint.h>

#ifdef __cplusplus
extern "C" {
#endif

enum {
    KOMPOUN_OK = 0,
    KOMPOUN_IO = 1,          /* reading or writing a file failed */
    KOMPOUN_INVALID = 2,     /* invalid argument, or invalid data in a package / cabinet */
    KOMPOUN_NOT_FOUND = 3,   /* no such table, stream, file */
    KOMPOUN_EXISTS = 4,      /* a table that already exists, a duplicate primary key */
    KOMPOUN_UNSUPPORTED = 5, /* outside what the backend implements (the message says what) */
    KOMPOUN_PANIC = 6,       /* the crate panicked (e.g. more strings than the msi crate can write) */
};

const char* kompoun_last_error(void);
void kompoun_free_bytes(uint8_t* data, size_t length);

/* ---- databases ------------------------------------------------------------------------------------------------ */

typedef struct kompoun_db kompoun_db;

enum { KOMPOUN_OPEN_READ = 0, KOMPOUN_OPEN_CREATE = 1 };

/* KOMPOUN_OPEN_CREATE replaces the file. A created database that is closed without kompoun_db_commit is removed (as
 * msi.dll discards an uncommitted database). */
int32_t kompoun_db_open(const char* path, int32_t mode, kompoun_db** out);
void kompoun_db_close(kompoun_db* db);
int32_t kompoun_db_commit(kompoun_db* db);
int32_t kompoun_db_codepage(kompoun_db* db, int32_t* codepage);
int32_t kompoun_db_set_codepage(kompoun_db* db, int32_t codepage);

enum { KOMPOUN_COL_INT16 = 0, KOMPOUN_COL_INT32 = 1, KOMPOUN_COL_STRING = 2, KOMPOUN_COL_BINARY = 3 };

typedef struct {
    const char* name;
    int32_t type;    /* KOMPOUN_COL_* */
    int32_t width;   /* strings: the maximum length in characters, 0 for LONGCHAR; otherwise ignored */
    uint8_t nullable;
    uint8_t localizable;
    uint8_t primary_key;
} kompoun_column;

/* Creates a table. The msi crate adds _Validation rows for every table it creates; kompoun_db_create_table removes
 * them again (msi.dll writes none), and "_Validation" itself (which the crate creates with the package) is accepted
 * when its columns are the standard ones. */
int32_t kompoun_db_create_table(kompoun_db* db, const char* table, const kompoun_column* columns, size_t count);

enum { KOMPOUN_CELL_NULL = 0, KOMPOUN_CELL_INT = 1, KOMPOUN_CELL_STRING = 2, KOMPOUN_CELL_STREAM = 3 };

typedef struct {
    int32_t kind;      /* KOMPOUN_CELL_* */
    int32_t integer;   /* KOMPOUN_CELL_INT */
    const char* text;  /* KOMPOUN_CELL_STRING: the value. KOMPOUN_CELL_STREAM: insert: the file whose content becomes
                          the stream; select: the stream name */
} kompoun_cell;

/* Inserts one row (count = the number of columns). Rows are checked at once (types, NOT NULL, duplicate keys) and
 * written in batches; a stream cell writes the stream "<table>.<key>[.<key>...]" as msi.dll names it. Into
 * "_Streams" (Name, Data) it writes the stream <Name>. */
int32_t kompoun_db_insert(kompoun_db* db, const char* table, const kompoun_cell* cells, size_t count);

typedef struct kompoun_rows kompoun_rows;

/* The columns and (with_rows) the rows of a table, or of "_Tables" (Name), "_Streams" (Name, Data) and "_Storages"
 * (Name, Data). Binary cells are KOMPOUN_CELL_STREAM with the stream name, or KOMPOUN_CELL_NULL when the stream does
 * not exist. */
int32_t kompoun_db_select(kompoun_db* db, const char* table, int32_t with_rows, kompoun_rows** out);
void kompoun_rows_free(kompoun_rows* rows);
size_t kompoun_rows_column_count(const kompoun_rows* rows);
/* The column's name stays valid while the rows live. */
int32_t kompoun_rows_column(const kompoun_rows* rows, size_t index, kompoun_column* out);
size_t kompoun_rows_count(const kompoun_rows* rows);
/* Texts stay valid while the rows live. */
int32_t kompoun_rows_cell(const kompoun_rows* rows, size_t row, size_t column, kompoun_cell* out);

int32_t kompoun_db_read_stream(kompoun_db* db, const char* name, uint8_t** data, size_t* length);

/* ---- summary information -------------------------------------------------------------------------------------- */

enum {
    KOMPOUN_VT_EMPTY = 0,
    KOMPOUN_VT_I2 = 2,
    KOMPOUN_VT_I4 = 3,
    KOMPOUN_VT_LPSTR = 30,
    KOMPOUN_VT_FILETIME = 64,
};

typedef struct {
    int32_t type;       /* KOMPOUN_VT_* */
    int32_t integer;    /* VT_I2, VT_I4 */
    uint64_t filetime;  /* VT_FILETIME: 100 ns intervals since 1601-01-01 UTC */
    uint8_t* text;      /* VT_LPSTR, UTF-8. get: allocated by the crate (kompoun_free_bytes); set: the caller's */
    size_t text_length;
} kompoun_property;

/* The properties kompou reads and writes: 1 (code page), 2-9, 18 (strings, as stored), 11-13 (times), 14, 15, 16, 19
 * (integers). A property that is not set is VT_EMPTY. Others are KOMPOUN_UNSUPPORTED. */
int32_t kompoun_summary_get(kompoun_db* db, uint32_t property, kompoun_property* out);
int32_t kompoun_summary_set(kompoun_db* db, uint32_t property, const kompoun_property* value);

/* ---- code pages ----------------------------------------------------------------------------------------------- */

/* The ANSI code pages of the cultures kompou knows: 874, 932, 936, 949, 950, 1250-1258 (encoding_rs; the differences
 * from Windows are corrected in Phase 4). Others are KOMPOUN_UNSUPPORTED.
 *
 * encode: characters the code page cannot represent become '?' and set *unmappable (WC_NO_BEST_FIT_CHARS: no best
 * fit). decode: with strict, malformed input is KOMPOUN_INVALID; without, it becomes U+FFFD. */
int32_t kompoun_codepage_encode(int32_t codepage, const char* utf8, size_t length, uint8_t** out, size_t* out_length,
                               uint8_t* unmappable);
int32_t kompoun_codepage_decode(int32_t codepage, const uint8_t* bytes, size_t length, uint8_t strict, uint8_t** utf8,
                               size_t* utf8_length);

/* ---- cabinets ------------------------------------------------------------------------------------------------- */

enum { KOMPOUN_CAB_NONE = 0, KOMPOUN_CAB_MSZIP = 1 };

typedef struct {
    const char* source_path;
    const char* name;      /* the name in the cabinet */
    int32_t compression;   /* KOMPOUN_CAB_*; a change of compression starts a new folder */
    uint16_t dos_date;
    uint16_t dos_time;
    uint16_t attributes;   /* _A_RDONLY, _A_HIDDEN, _A_SYSTEM, _A_ARCH, _A_EXEC */
} kompoun_cab_file;

/* Writes a cabinet with the files in order (none or MSZIP; LZX cannot be written). A failed cabinet is removed. */
int32_t kompoun_cab_create(const char* cab_path, const kompoun_cab_file* files, size_t count);

typedef struct kompoun_cab kompoun_cab;

typedef struct {
    const char* name;  /* valid while the cabinet is open */
    uint32_t size;
    uint16_t dos_date;
    uint16_t dos_time;
    uint16_t attributes;
    uint16_t folder;
} kompoun_cab_info;

/* KOMPOUN_INVALID when the file is not a cabinet. */
int32_t kompoun_cab_open(const char* path, kompoun_cab** out);
void kompoun_cab_close(kompoun_cab* cab);
size_t kompoun_cab_count(const kompoun_cab* cab);
int32_t kompoun_cab_entry(const kompoun_cab* cab, size_t index, kompoun_cab_info* out);
/* Hands the content of entry `index` to `sink` in pieces; a non-zero return from `sink` stops with KOMPOUN_IO.
 * KOMPOUN_UNSUPPORTED for a Quantum folder (the cab crate cannot read Quantum). */
typedef int32_t (*kompoun_cab_sink)(void* context, const uint8_t* data, size_t length);
int32_t kompoun_cab_read(kompoun_cab* cab, size_t index, kompoun_cab_sink sink, void* context);

#ifdef __cplusplus
}
#endif
