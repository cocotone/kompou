/* Phase 0 probe for the gnome backend.
 * Temporary: removed when Phase 0 is over.
 *
 * Writes with libmsi the way kompou writes with msi.dll (src/msi/Writer.cpp): the code page through
 * an imported _ForceCodepage.idt, CREATE TABLE, rows inserted one by one, _Streams, summary info.
 *
 *   libmsi-probe copy <in.msi> <out.msi>      rewrite a package
 *   libmsi-probe strings <count> <out.msi>    write <count> distinct strings (3-byte string refs)
 *   libmsi-probe guid <out.msi>               insert values msi.dll accepts but the msi crate rejects
 *   libmsi-probe codepage <in.msi>            the database code page as libmsi reads it
 *   libmsi-probe rows <in.msi> <table>        print a table's column names and rows as libmsi reads them
 */
#include <libmsi.h>
#include <gsf/gsf-infile.h>
#include <gsf/gsf-infile-msole.h>
#include <gsf/gsf-input-stdio.h>
#include <gio/gio.h>
#include <glib/gstdio.h>
#include <stdio.h>
#include <string.h>
#include <stdlib.h>

static void die(const char *what, GError *err) {
    fprintf(stderr, "error: %s: %s\n", what, err ? err->message : "failed");
    exit(1);
}

static LibmsiQuery *run(LibmsiDatabase *db, const char *sql, LibmsiRecord *params) {
    GError *err = NULL;
    LibmsiQuery *q = libmsi_query_new(db, sql, &err);
    if (!q) die(sql, err);
    if (!libmsi_query_execute(q, params, &err)) die(sql, err);
    return q;
}

static void set_codepage(LibmsiDatabase *db, int codepage) {
    /* Same as Writer.cpp: import a _ForceCodepage.idt. */
    gchar *dir = g_dir_make_tmp("libmsi-probe-XXXXXX", NULL);
    gchar *path = g_build_filename(dir, "_ForceCodepage.idt", NULL);
    gchar *text = g_strdup_printf("\r\n\r\n%d\t_ForceCodepage\r\n", codepage);
    g_file_set_contents(path, text, -1, NULL);
    GError *err = NULL;
    if (!libmsi_database_import(db, path, &err)) die("import _ForceCodepage", err);
    g_unlink(path);
    g_rmdir(dir);
    g_free(text); g_free(path); g_free(dir);
}

/* The name of a table's stream in the compound file (the MSI name encoding, with the table prefix), UTF-8. */
static gchar *table_stream_name(const char *name) {
    gunichar out[128];
    int n = 0;
    out[n++] = 0x4840;
    for (const char *c = name; *c && n < 126; ) {
        int a = g_ascii_isdigit(*c) ? *c - '0' : g_ascii_isupper(*c) ? *c - 'A' + 10 : g_ascii_islower(*c) ? *c - 'a' + 36
              : *c == '.' ? 62 : *c == '_' ? 63 : -1;
        if (a < 0) { out[n++] = (unsigned char)*c++; continue; }
        const char *d = c + 1;
        int b = !*d ? -1 : g_ascii_isdigit(*d) ? *d - '0' : g_ascii_isupper(*d) ? *d - 'A' + 10 : g_ascii_islower(*d) ? *d - 'a' + 36
              : *d == '.' ? 62 : *d == '_' ? 63 : -1;
        if (b >= 0) { out[n++] = 0x3800 + a + (b << 6); c += 2; }
        else { out[n++] = 0x4800 + a; c += 1; }
    }
    return g_ucs4_to_utf8(out, n, NULL, NULL, NULL);
}

static guint8 *read_table_stream(GsfInfile *ole, const char *table, gsize *size) {
    gchar *name = table_stream_name(table);
    GsfInput *in = gsf_infile_child_by_name(ole, name);
    g_free(name);
    if (!in) die(table, NULL);
    *size = (gsize)gsf_input_size(in);
    guint8 *buf = g_malloc(*size + 1);
    if (*size && !gsf_input_read(in, *size, buf)) die(table, NULL);
    g_object_unref(in);
    return buf;
}

/* The strings of a package's pool in id order (entries with a zero refcount skipped), as UTF-8. */
static GPtrArray *source_strings(const char *path) {
    GError *err = NULL;
    GsfInput *file = gsf_input_stdio_new(path, &err);
    if (!file) die(path, err);
    GsfInfile *ole = gsf_infile_msole_new(file, &err);
    if (!ole) die(path, err);
    gsize psize, dsize;
    guint8 *pool = read_table_stream(ole, "_StringPool", &psize), *data = read_table_stream(ole, "_StringData", &dsize);
    guint32 id = (pool[0] | pool[1] << 8 | pool[2] << 16 | (guint32)pool[3] << 24) & 0x7fffffff;
    gchar *charset = id == 0 ? g_strdup("CP1252") : id == 65001 ? g_strdup("UTF-8") : g_strdup_printf("CP%u", id);
    GPtrArray *out = g_ptr_array_new_with_free_func(g_free);
    gsize i = 4, off = 0;
    while (i + 4 <= psize) {
        gsize len = pool[i] | pool[i + 1] << 8;
        guint16 refs = pool[i + 2] | pool[i + 3] << 8;
        i += 4;
        if (len == 0 && refs != 0) { len = pool[i] | pool[i + 1] << 8 | pool[i + 2] << 16 | (gsize)pool[i + 3] << 24; i += 4; }
        if (refs && len && off + len <= dsize) {
            gchar *s = g_convert((const gchar *)data + off, len, "UTF-8", charset, NULL, NULL, &err);
            if (!s) die("string pool conversion", err);
            g_ptr_array_add(out, s);
        }
        off += len;
    }
    g_free(charset); g_free(pool); g_free(data);
    g_object_unref(ole); g_object_unref(file);
    return out;
}

static int get_codepage(LibmsiDatabase *db) {
    gchar *dir = g_dir_make_tmp("libmsi-probe-XXXXXX", NULL);
    gchar *path = g_build_filename(dir, "cp.idt", NULL);
    FILE *f = fopen(path, "w+");
    GError *err = NULL;
    if (!libmsi_database_export(db, "_ForceCodepage", fileno(f), &err)) die("export _ForceCodepage", err);
    fflush(f);
    gchar *text = NULL;
    g_file_get_contents(path, &text, NULL, NULL);
    fclose(f);
    g_unlink(path); g_rmdir(dir);
    int cp = 0;
    /* "\r\n\r\n<codepage>\t_ForceCodepage\r\n" */
    for (char *p = text; p && *p; ++p)
        if (*p >= '0' && *p <= '9') { cp = atoi(p); break; }
    g_free(text); g_free(path); g_free(dir);
    return cp;
}

/* "s72" -> "CHAR(72) NOT NULL", "L0" -> "LONGCHAR LOCALIZABLE", "i2" -> "SHORT NOT NULL", "v0" -> "OBJECT ..." */
static gchar *column_sql(const char *name, const char *type) {
    char k = type[0];
    int n = atoi(type + 1);
    gboolean nullable = (k >= 'A' && k <= 'Z');
    char lower = (char)g_ascii_tolower(k);
    const char *loc = "";
    gchar *base;
    if (lower == 'l') { loc = " LOCALIZABLE"; lower = 's'; }
    if (lower == 's') base = n ? g_strdup_printf("CHAR(%d)", n) : g_strdup("LONGCHAR");
    else if (lower == 'i') base = g_strdup(n == 2 ? "SHORT" : "LONG");
    else base = g_strdup("OBJECT");
    gchar *sql = g_strdup_printf("`%s` %s%s%s", name, base, nullable ? "" : " NOT NULL", loc);
    g_free(base);
    return sql;
}

static void copy_summary(LibmsiDatabase *src, LibmsiDatabase *dst) {
    GError *err = NULL;
    LibmsiSummaryInfo *in = libmsi_summary_info_new(src, 0, &err);
    if (!in) die("summary (read)", err);
    LibmsiSummaryInfo *out = libmsi_summary_info_new(dst, 20, &err);
    if (!out) die("summary (write)", err);
    for (int pid = 1; pid <= 19; ++pid) {
        LibmsiPropertyType t = libmsi_summary_info_get_property_type(in, pid, NULL);
        gboolean ok = TRUE;
        if (t == LIBMSI_PROPERTY_TYPE_INT) ok = libmsi_summary_info_set_int(out, pid, libmsi_summary_info_get_int(in, pid, NULL), &err);
        else if (t == LIBMSI_PROPERTY_TYPE_STRING) ok = libmsi_summary_info_set_string(out, pid, libmsi_summary_info_get_string(in, pid, NULL), &err);
        else if (t == LIBMSI_PROPERTY_TYPE_FILETIME) ok = libmsi_summary_info_set_filetime(out, pid, libmsi_summary_info_get_filetime(in, pid, NULL), &err);
        if (!ok) { fprintf(stderr, "summary property %d: %s\n", pid, err ? err->message : "?"); g_clear_error(&err); }
    }
    if (!libmsi_summary_info_persist(out, &err)) die("summary persist", err);
    g_object_unref(in); g_object_unref(out);
}

static int copy(const char *src_path, const char *dst_path) {
    GError *err = NULL;
    LibmsiDatabase *src = libmsi_database_new(src_path, LIBMSI_DB_FLAGS_READONLY, NULL, &err);
    if (!src) die(src_path, err);
    g_unlink(dst_path);
    LibmsiDatabase *dst = libmsi_database_new(dst_path, LIBMSI_DB_FLAGS_CREATE, dst_path, &err);
    if (!dst) die(dst_path, err);

    int cp = get_codepage(src);
    printf("codepage %d\n", cp);
    set_codepage(dst, cp);

    /* The source's strings first, in its pool order: Windows Installer processes rows in table order,
     * which is the order of the key string ids, and ids follow the order strings are first added (kompou
     * adds them in its own order; copying table by table would not). The table is dropped at the end. */
    GPtrArray *pool = source_strings(src_path);
    g_object_unref(run(dst, "CREATE TABLE `ProbeStringOrder` (`Id` LONG NOT NULL, `Value` LONGCHAR PRIMARY KEY `Id`)", NULL));
    for (guint i = 0; i < pool->len; ++i) {
        LibmsiRecord *r = libmsi_record_new(2);
        libmsi_record_set_int(r, 1, (int)i);
        libmsi_record_set_string(r, 2, g_ptr_array_index(pool, i));
        g_object_unref(run(dst, "INSERT INTO `ProbeStringOrder` (`Id`, `Value`) VALUES (?, ?)", r));
        g_object_unref(r);
    }
    g_ptr_array_free(pool, TRUE);

    GPtrArray *tables = g_ptr_array_new_with_free_func(g_free);
    LibmsiQuery *q = run(src, "SELECT `Name` FROM `_Tables`", NULL);
    LibmsiRecord *rec;
    while ((rec = libmsi_query_fetch(q, NULL))) {
        g_ptr_array_add(tables, libmsi_record_get_string(rec, 1));
        g_object_unref(rec);
    }
    g_object_unref(q);

    int rejected = 0;
    for (guint t = 0; t < tables->len; ++t) {
        const char *name = g_ptr_array_index(tables, t);
        gchar *select = g_strdup_printf("SELECT * FROM `%s`", name);
        LibmsiQuery *sq = run(src, select, NULL);
        LibmsiRecord *names = libmsi_query_get_column_info(sq, LIBMSI_COL_INFO_NAMES, NULL);
        LibmsiRecord *types = libmsi_query_get_column_info(sq, LIBMSI_COL_INFO_TYPES, NULL);
        guint n = libmsi_record_get_field_count(names);
        LibmsiRecord *keys = libmsi_database_get_primary_keys(src, name, NULL);

        GString *create = g_string_new(NULL), *insert = g_string_new(NULL), *marks = g_string_new(NULL);
        g_string_printf(create, "CREATE TABLE `%s` (", name);
        g_string_printf(insert, "INSERT INTO `%s` (", name);
        gboolean *is_stream = g_new0(gboolean, n + 1), *is_int = g_new0(gboolean, n + 1);
        for (guint i = 1; i <= n; ++i) {
            gchar *cn = libmsi_record_get_string(names, i), *ct = libmsi_record_get_string(types, i);
            gchar *col = column_sql(cn, ct);
            g_string_append_printf(create, "%s%s", i > 1 ? ", " : "", col);
            g_string_append_printf(insert, "%s`%s`", i > 1 ? ", " : "", cn);
            g_string_append(marks, i > 1 ? ", ?" : "?");
            is_stream[i] = g_ascii_tolower(ct[0]) == 'v';
            is_int[i] = g_ascii_tolower(ct[0]) == 'i';
            g_free(col); g_free(cn); g_free(ct);
        }
        g_string_append(create, " PRIMARY KEY ");
        for (guint k = 1; keys && k <= libmsi_record_get_field_count(keys); ++k) {
            gchar *kn = libmsi_record_get_string(keys, k);
            g_string_append_printf(create, "%s`%s`", k > 1 ? ", " : "", kn);
            g_free(kn);
        }
        g_string_append(create, ")");
        g_string_append_printf(insert, ") VALUES (%s)", marks->str);
        g_object_unref(run(dst, create->str, NULL));

        while ((rec = libmsi_query_fetch(sq, NULL))) {
            LibmsiRecord *row = libmsi_record_new(n);
            for (guint i = 1; i <= n; ++i) {
                if (libmsi_record_is_null(rec, i)) continue;
                if (is_int[i]) libmsi_record_set_int(row, i, libmsi_record_get_int(rec, i));
                else if (is_stream[i]) {
                    GInputStream *in = libmsi_record_get_stream(rec, i);
                    GByteArray *buf = g_byte_array_new();
                    guint8 chunk[65536];
                    gssize got;
                    while (in && (got = g_input_stream_read(in, chunk, sizeof chunk, NULL, NULL)) > 0) g_byte_array_append(buf, chunk, (guint)got);
                    if (in) g_object_unref(in);
                    gsize len = buf->len;
                    GInputStream *mem = g_memory_input_stream_new_from_data(g_byte_array_free(buf, FALSE), (gssize)len, g_free);
                    libmsi_record_set_stream(row, i, mem, len, NULL, NULL);
                    g_object_unref(mem);
                } else {
                    gchar *s = libmsi_record_get_string(rec, i);
                    libmsi_record_set_string(row, i, s);
                    g_free(s);
                }
            }
            LibmsiQuery *iq = libmsi_query_new(dst, insert->str, &err);
            if (!iq || !libmsi_query_execute(iq, row, &err)) {
                gchar *k = libmsi_record_get_string(rec, 1);
                printf("REJECTED %s %s: %s\n", name, k ? k : "", err ? err->message : "?");
                g_free(k);
                g_clear_error(&err);
                ++rejected;
            }
            if (iq) g_object_unref(iq);
            g_object_unref(row);
            g_object_unref(rec);
        }
        g_object_unref(sq);
        g_object_unref(names); g_object_unref(types);
        if (keys) g_object_unref(keys);
        g_string_free(create, TRUE); g_string_free(insert, TRUE); g_string_free(marks, TRUE);
        g_free(is_stream); g_free(is_int); g_free(select);
    }
    printf("tables %u\n", tables->len);

    /* _Streams entries that are not OBJECT column data (e.g. the embedded cabinet). */
    int streams = 0;
    q = run(src, "SELECT `Name`, `Data` FROM `_Streams`", NULL);
    while ((rec = libmsi_query_fetch(q, NULL))) {
        gchar *sname = libmsi_record_get_string(rec, 1);
        if (sname[0] == '\005') { g_free(sname); g_object_unref(rec); continue; } /* summary information */
        LibmsiQuery *exists = libmsi_query_new(dst, "SELECT `Name` FROM `_Streams` WHERE `Name` = ?", NULL);
        LibmsiRecord *p = libmsi_record_new(1);
        libmsi_record_set_string(p, 1, sname);
        libmsi_query_execute(exists, p, NULL);
        LibmsiRecord *found = libmsi_query_fetch(exists, NULL);
        if (!found) {
            LibmsiRecord *row = libmsi_record_new(2);
            libmsi_record_set_string(row, 1, sname);
            GInputStream *in = libmsi_record_get_stream(rec, 2);
            GByteArray *buf = g_byte_array_new();
            guint8 chunk[65536];
            gssize got;
            while ((got = g_input_stream_read(in, chunk, sizeof chunk, NULL, NULL)) > 0) g_byte_array_append(buf, chunk, (guint)got);
            g_object_unref(in);
            gsize len = buf->len;
            GInputStream *mem = g_memory_input_stream_new_from_data(g_byte_array_free(buf, FALSE), (gssize)len, g_free);
            libmsi_record_set_stream(row, 2, mem, len, NULL, NULL);
            g_object_unref(run(dst, "INSERT INTO `_Streams` (`Name`, `Data`) VALUES (?, ?)", row));
            g_object_unref(mem); g_object_unref(row);
            ++streams;
        } else {
            g_object_unref(found);
        }
        g_object_unref(p); g_object_unref(exists);
        g_free(sname);
        g_object_unref(rec);
    }
    g_object_unref(q);
    printf("extra streams %d\n", streams);

    g_object_unref(run(dst, "DROP TABLE `ProbeStringOrder`", NULL));
    copy_summary(src, dst);
    if (!libmsi_database_commit(dst, &err)) die("commit", err);
    printf("rejected-rows %d\n", rejected);
    g_object_unref(dst); g_object_unref(src);
    return rejected ? 3 : 0;
}

static int strings(int count, const char *dst_path) {
    GError *err = NULL;
    g_unlink(dst_path);
    LibmsiDatabase *db = libmsi_database_new(dst_path, LIBMSI_DB_FLAGS_CREATE, dst_path, &err);
    if (!db) die(dst_path, err);
    set_codepage(db, 1252);
    g_object_unref(run(db, "CREATE TABLE `Big` (`Key` CHAR(72) NOT NULL, `Value` LONGCHAR PRIMARY KEY `Key`)", NULL));
    gint64 t0 = g_get_monotonic_time();
    for (int i = 0; i < count / 2; ++i) {
        LibmsiRecord *row = libmsi_record_new(2);
        gchar *k = g_strdup_printf("k%d", i), *v = g_strdup_printf("v%d", i);
        libmsi_record_set_string(row, 1, k);
        libmsi_record_set_string(row, 2, v);
        g_object_unref(run(db, "INSERT INTO `Big` (`Key`, `Value`) VALUES (?, ?)", row));
        g_object_unref(row); g_free(k); g_free(v);
    }
    if (!libmsi_database_commit(db, &err)) die("commit", err);
    g_object_unref(db);
    printf("strings %d: written in %.2fs\n", count, (g_get_monotonic_time() - t0) / 1e6);
    db = libmsi_database_new(dst_path, LIBMSI_DB_FLAGS_READONLY, NULL, &err);
    if (!db) die("reopen", err);
    LibmsiQuery *q = run(db, "SELECT `Key`, `Value` FROM `Big`", NULL);
    int rows = 0, bad = 0;
    LibmsiRecord *rec;
    while ((rec = libmsi_query_fetch(q, NULL))) {
        gchar *k = libmsi_record_get_string(rec, 1), *v = libmsi_record_get_string(rec, 2);
        if (!k || !v || k[0] != 'k' || v[0] != 'v' || strcmp(k + 1, v + 1) != 0) ++bad;
        g_free(k); g_free(v);
        g_object_unref(rec);
        ++rows;
    }
    printf("read back rows %d, mismatched %d\n", rows, bad);
    g_object_unref(q); g_object_unref(db);
    return bad ? 3 : 0;
}

static int guid(const char *dst_path) {
    GError *err = NULL;
    g_unlink(dst_path);
    LibmsiDatabase *db = libmsi_database_new(dst_path, LIBMSI_DB_FLAGS_CREATE, dst_path, &err);
    if (!db) die(dst_path, err);
    g_object_unref(run(db, "CREATE TABLE `Component` (`Component` CHAR(72) NOT NULL, `ComponentId` CHAR(38) PRIMARY KEY `Component`)", NULL));
    g_object_unref(run(db, "CREATE TABLE `_Validation` (`Table` CHAR(32) NOT NULL, `Column` CHAR(32) NOT NULL, `Nullable` CHAR(4) NOT NULL, "
                           "`MinValue` LONG, `MaxValue` LONG, `KeyTable` CHAR(255), `KeyColumn` SHORT, `Category` CHAR(32), `Set` CHAR(255), "
                           "`Description` CHAR(255) PRIMARY KEY `Table`, `Column`)", NULL));
    const char *rows[][2] = {{"c1", "not-a-guid"}, {"c2", "{0d6f2b8e-9a1c-4c1e-8d3b-1f2e3d4c5b6a}"}};
    for (int i = 0; i < 2; ++i) {
        LibmsiRecord *r = libmsi_record_new(2);
        libmsi_record_set_string(r, 1, rows[i][0]);
        libmsi_record_set_string(r, 2, rows[i][1]);
        LibmsiQuery *q = libmsi_query_new(db, "INSERT INTO `Component` (`Component`, `ComponentId`) VALUES (?, ?)", &err);
        gboolean ok = q && libmsi_query_execute(q, r, &err);
        printf("insert %s into a Guid column: %s\n", rows[i][1], ok ? "accepted" : err->message);
        g_clear_error(&err);
        if (q) g_object_unref(q);
        g_object_unref(r);
    }
    LibmsiRecord *v = libmsi_record_new(8);
    libmsi_record_set_string(v, 1, "Component"); libmsi_record_set_string(v, 2, "KeyPath"); libmsi_record_set_string(v, 3, "Y");
    libmsi_record_set_string(v, 4, "File;Registry;ODBCDataSource"); libmsi_record_set_int(v, 5, 1);
    libmsi_record_set_string(v, 6, "Identifier"); libmsi_record_set_string(v, 7, "Guid"); libmsi_record_set_string(v, 8, "");
    LibmsiQuery *q = libmsi_query_new(db, "INSERT INTO `_Validation` (`Table`, `Column`, `Nullable`, `KeyTable`, `KeyColumn`, `Category`, `Set`, `Description`) "
                                          "VALUES (?, ?, ?, ?, ?, ?, ?, ?)", &err);
    gboolean ok = q && libmsi_query_execute(q, v, &err);
    printf("insert a _Validation row with KeyTable 'File;Registry;ODBCDataSource': %s\n", ok ? "accepted" : err->message);
    if (!libmsi_database_commit(db, &err)) die("commit", err);
    return 0;
}

static int rows(const char *path, const char *table) {
    GError *err = NULL;
    LibmsiDatabase *db = libmsi_database_new(path, LIBMSI_DB_FLAGS_READONLY, NULL, &err);
    if (!db) die(path, err);
    gchar *sql = g_strdup_printf("SELECT * FROM `%s`", table);
    LibmsiQuery *q = run(db, sql, NULL);
    LibmsiRecord *names = libmsi_query_get_column_info(q, LIBMSI_COL_INFO_NAMES, NULL);
    guint n = libmsi_record_get_field_count(names);
    for (guint i = 1; i <= n; ++i) { gchar *s = libmsi_record_get_string(names, i); printf("%s%s", i > 1 ? " | " : "", s); g_free(s); }
    printf("\n");
    LibmsiRecord *rec;
    int count = 0;
    while ((rec = libmsi_query_fetch(q, NULL))) {
        if (count++ < 5) {
            for (guint i = 1; i <= n; ++i) {
                gchar *s = libmsi_record_is_null(rec, i) ? g_strdup("NULL") : libmsi_record_get_string(rec, i);
                printf("%s%s", i > 1 ? " | " : "", s ? s : "?");
                g_free(s);
            }
            printf("\n");
        }
        g_object_unref(rec);
    }
    printf("rows %d\n", count);
    g_free(sql);
    return 0;
}

int main(int argc, char **argv) {
    if (argc == 4 && !strcmp(argv[1], "rows")) return rows(argv[2], argv[3]);
    if (argc == 3 && !strcmp(argv[1], "codepage")) {
        GError *err = NULL;
        LibmsiDatabase *db = libmsi_database_new(argv[2], LIBMSI_DB_FLAGS_READONLY, NULL, &err);
        if (!db) die(argv[2], err);
        printf("%d\n", get_codepage(db));
        return 0;
    }
    if (argc == 4 && !strcmp(argv[1], "copy")) return copy(argv[2], argv[3]);
    if (argc == 4 && !strcmp(argv[1], "strings")) return strings(atoi(argv[2]), argv[3]);
    if (argc == 3 && !strcmp(argv[1], "guid")) return guid(argv[2]);
    fprintf(stderr, "usage: see the comment at the top of probe.c\n");
    return 2;
}
