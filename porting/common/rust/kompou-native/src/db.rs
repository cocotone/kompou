//! Databases with the msi crate. The C++ side (porting/common/rust/src) turns the root's SQL, views and records
//! into these table operations.
//!
//! What differs from msi.dll and how it is bridged:
//! - The crate creates `_Validation` with the package and adds rows to it for every table it creates. msi.dll writes
//!   none (kompou writes its own). The rows are removed right away; `CREATE TABLE _Validation` is accepted when its
//!   columns are the standard ones.
//! - The crate checks values on insert against the column's category, range and enumeration. The columns are created
//!   without them (msi.dll checks only types, NOT NULL and duplicate keys; Phase 0).
//! - The crate rewrites a table's stream on every insert. Rows are checked one by one (so that the failing row is the
//!   one reported, as with msi.dll) and written in batches.
//! - Binary (OBJECT) cells: the crate stores a marker (1, or 0 for NULL: patches/msi/0008); the data is the stream
//!   `<table>.<key>[.<key>...]`. A marked cell whose stream does not exist reads as NULL.

use crate::{arg_bytes, arg_str, give_bytes, guard, Error, Result, EXISTS, NOT_FOUND};
use msi::{CodePage, Column, ColumnType, Delete, Expr, Insert, Package, PackageType, Select, Value};
use std::collections::HashSet;
use std::ffi::{c_char, CString};
use std::fs::{File, OpenOptions};
use std::io::{Read, Write};
use std::path::PathBuf;
use std::time::{Duration, SystemTime, UNIX_EPOCH};

const READ: i32 = 0;
const CREATE: i32 = 1;

const COL_INT16: i32 = 0;
const COL_INT32: i32 = 1;
const COL_STRING: i32 = 2;
const COL_BINARY: i32 = 3;

const CELL_NULL: i32 = 0;
const CELL_INT: i32 = 1;
const CELL_STRING: i32 = 2;
const CELL_STREAM: i32 = 3;

const VT_EMPTY: i32 = 0;
const VT_I2: i32 = 2;
const VT_I4: i32 = 3;
const VT_LPSTR: i32 = 30;
const VT_FILETIME: i32 = 64;

const VALIDATION: &str = "_Validation";

#[repr(C)]
pub struct CColumn {
    name: *const c_char,
    kind: i32,
    width: i32,
    nullable: u8,
    localizable: u8,
    primary_key: u8,
}

#[repr(C)]
pub struct CCell {
    kind: i32,
    integer: i32,
    text: *const c_char,
}

#[repr(C)]
pub struct CProperty {
    kind: i32,
    integer: i32,
    filetime: u64,
    text: *mut u8,
    text_length: usize,
}

/// Rows checked but not yet written (all for one table).
struct Pending {
    table: String,
    rows: Vec<Vec<Value>>,
    /// Primary keys of the rows already in the table and of the pending ones.
    keys: HashSet<Vec<Value>>,
}

pub struct Database {
    package: Option<Package<File>>,
    path: PathBuf,
    created: bool,
    committed: bool,
    pending: Option<Pending>,
    /// Set when the crate panicked: the package may be inconsistent.
    broken: Option<String>,
}

#[derive(Clone)]
struct ColumnInfo {
    name: CString,
    kind: i32,
    width: i32,
    nullable: bool,
    localizable: bool,
    key: bool,
}

enum Cell {
    Null,
    Int(i32),
    Str(CString),
    Stream(CString),
}

pub struct Rows {
    columns: Vec<ColumnInfo>,
    rows: Vec<Vec<Cell>>,
}

fn column_info(c: &Column) -> Result<ColumnInfo> {
    let (kind, width) = match c.coltype() {
        ColumnType::Int16 => (COL_INT16, 2),
        ColumnType::Int32 => (COL_INT32, 4),
        ColumnType::Str(n) => (COL_STRING, n as i32),
        ColumnType::Binary => (COL_BINARY, 0),
    };
    Ok(ColumnInfo {
        name: cstring(c.name())?,
        kind,
        width,
        nullable: c.is_nullable(),
        localizable: c.is_localizable(),
        key: c.is_primary_key(),
    })
}

fn cstring(s: &str) -> Result<CString> {
    CString::new(s).map_err(|_| Error::invalid(format!("{s:?} contains NUL")))
}

fn special_column(name: &str, kind: i32, width: i32, key: bool) -> ColumnInfo {
    ColumnInfo { name: CString::new(name).unwrap(), kind, width, nullable: !key, localizable: false, key }
}

/// The stream that holds a binary cell: the table name and the primary key values, joined with '.' (msi.dll).
fn binary_stream_name(table: &str, key_values: &[&Value]) -> String {
    let mut name = table.to_string();
    for v in key_values {
        name.push('.');
        match v {
            Value::Str(s) => name.push_str(s),
            Value::Int(i) => name.push_str(&i.to_string()),
            Value::Null | Value::Binary => {}
        }
    }
    name
}

fn filetime_to_system_time(filetime: u64) -> SystemTime {
    const UNIX: u64 = 116_444_736_000_000_000;
    if filetime >= UNIX {
        UNIX_EPOCH + Duration::from_nanos((filetime - UNIX).saturating_mul(100))
    } else {
        UNIX_EPOCH - Duration::from_nanos((UNIX - filetime).saturating_mul(100))
    }
}

fn system_time_to_filetime(t: SystemTime) -> u64 {
    const UNIX: u64 = 116_444_736_000_000_000;
    match t.duration_since(UNIX_EPOCH) {
        Ok(d) => UNIX + (d.as_nanos() / 100) as u64,
        Err(e) => UNIX.saturating_sub((e.duration().as_nanos() / 100) as u64),
    }
}

impl Database {
    fn open(path: &str, mode: i32) -> Result<Self> {
        let (package, created) = match mode {
            READ => {
                let file = File::open(path).map_err(|e| Error::new(NOT_FOUND, format!("cannot open {path}: {e}")))?;
                (Package::open(file).map_err(|e| Error::invalid(format!("{path} is not a Windows Installer database: {e}")))?, false)
            }
            CREATE => {
                // cfb reads back what it writes: the file is opened for reading too.
                let file = OpenOptions::new().read(true).write(true).create(true).truncate(true).open(path)?;
                let mut package = Package::create(PackageType::Installer, file)?;
                // The rows the crate wrote for its own _Validation table (msi.dll creates a database without one).
                package.delete_rows(Delete::from(VALIDATION))?;
                (package, true)
            }
            _ => return Err(Error::unsupported(format!("open mode {mode}"))),
        };
        Ok(Self { package: Some(package), path: PathBuf::from(path), created, committed: false, pending: None, broken: None })
    }

    fn package(&mut self) -> Result<&mut Package<File>> {
        if let Some(why) = &self.broken {
            return Err(Error::new(crate::PANIC, format!("the database is unusable after an earlier failure: {why}")));
        }
        self.package.as_mut().ok_or_else(|| Error::invalid("the database is closed"))
    }

    fn writable(&mut self) -> Result<&mut Package<File>> {
        if !self.created {
            return Err(Error::unsupported("the database is open read-only (the rust backend opens existing databases read-only)"));
        }
        self.package()
    }

    /// Writes the pending rows. Every operation other than an insert into the same table calls it first.
    fn flush_pending(&mut self) -> Result<()> {
        if let Some(p) = self.pending.take() {
            if !p.rows.is_empty() {
                self.package()?.insert_rows(Insert::into(p.table.as_str()).rows(p.rows))?;
            }
        }
        Ok(())
    }

    fn create_table(&mut self, name: &str, columns: Vec<Column>) -> Result<()> {
        self.flush_pending()?;
        let package = self.writable()?;
        if name == VALIDATION {
            // The crate's _Validation: accepted when kompou asks for the same columns.
            let existing = package.get_table(VALIDATION).ok_or_else(|| Error::invalid("_Validation is missing"))?;
            let same = existing.columns().len() == columns.len()
                && existing.columns().iter().zip(&columns).all(|(a, b)| {
                    a.name() == b.name()
                        && a.coltype() == b.coltype()
                        && a.is_nullable() == b.is_nullable()
                        && a.is_primary_key() == b.is_primary_key()
                        && a.is_localizable() == b.is_localizable()
                });
            if !same {
                return Err(Error::unsupported("_Validation with other columns than the standard ones"));
            }
            return Ok(());
        }
        package.create_table(name, columns)?;
        package.delete_rows(Delete::from(VALIDATION).with(Expr::col("Table").eq(Expr::string(name))))?;
        Ok(())
    }

    fn insert(&mut self, table: &str, cells: &[CCell]) -> Result<()> {
        if table == "_Streams" {
            self.flush_pending()?;
            return self.insert_stream(cells);
        }
        if self.pending.as_ref().is_some_and(|p| p.table != table) {
            self.flush_pending()?;
        }
        let package = self.writable()?;
        let def = package
            .get_table(table)
            .ok_or_else(|| Error::new(NOT_FOUND, format!("table {table} does not exist")))?;
        let columns: Vec<Column> = def.columns().to_vec();
        if cells.len() != columns.len() {
            return Err(Error::invalid(format!(
                "table {table} has {} columns, the row has {} values",
                columns.len(),
                cells.len()
            )));
        }
        let key_indices = def.primary_key_indices();
        let mut values = Vec::with_capacity(cells.len());
        let mut stream_files = Vec::new();
        for (index, (cell, column)) in cells.iter().zip(&columns).enumerate() {
            let value = match cell.kind {
                CELL_NULL => Value::Null,
                CELL_INT => Value::Int(cell.integer),
                CELL_STRING => {
                    let s = arg_str(cell.text, "string value")?;
                    if s.is_empty() { Value::Null } else { Value::Str(s.to_string()) }
                }
                CELL_STREAM => {
                    stream_files.push((index, arg_str(cell.text, "stream file")?.to_string()));
                    Value::Binary
                }
                other => return Err(Error::invalid(format!("cell kind {other}"))),
            };
            if !column.is_valid_value(&value) {
                return Err(Error::invalid(format!("{value} is not a valid value for column {table}.{}", column.name())));
            }
            values.push(value);
        }
        let key: Vec<Value> = key_indices.iter().map(|&i| values[i].clone()).collect();

        if self.pending.is_none() {
            // The keys of the rows already in the table (to report a duplicate on this row, as msi.dll does).
            let package = self.package()?;
            let keys = package
                .select_rows(Select::table(table))?
                .map(|row| key_indices.iter().map(|&i| row[i].clone()).collect::<Vec<Value>>())
                .collect();
            self.pending = Some(Pending { table: table.to_string(), rows: Vec::new(), keys });
        }
        let pending = self.pending.as_mut().unwrap();
        if pending.keys.contains(&key) {
            let shown: Vec<String> = key.iter().map(|v| v.to_string()).collect();
            return Err(Error::new(EXISTS, format!("table {table} already has a row with the key {}", shown.join("/"))));
        }
        // The streams of the binary cells first: they do not touch the table.
        if !stream_files.is_empty() {
            let key_refs: Vec<&Value> = key_indices.iter().map(|&i| &values[i]).collect();
            let name = binary_stream_name(table, &key_refs);
            for (_, path) in &stream_files {
                let data = std::fs::read(path).map_err(|e| Error::new(crate::IO, format!("cannot read {path}: {e}")))?;
                self.write_stream(&name, &data)?;
            }
        }
        let pending = self.pending.as_mut().unwrap();
        pending.keys.insert(key);
        pending.rows.push(values);
        Ok(())
    }

    fn insert_stream(&mut self, cells: &[CCell]) -> Result<()> {
        if cells.len() != 2 || cells[0].kind != CELL_STRING || cells[1].kind != CELL_STREAM {
            return Err(Error::unsupported("_Streams rows other than (Name, Data from a file)"));
        }
        let name = arg_str(cells[0].text, "stream name")?.to_string();
        let path = arg_str(cells[1].text, "stream file")?;
        let data = std::fs::read(path).map_err(|e| Error::new(crate::IO, format!("cannot read {path}: {e}")))?;
        self.writable()?;
        if self.package()?.has_stream(&name) {
            return Err(Error::new(EXISTS, format!("the stream {name} already exists")));
        }
        self.write_stream(&name, &data)
    }

    fn write_stream(&mut self, name: &str, data: &[u8]) -> Result<()> {
        let mut writer = self.writable()?.write_stream(name)?;
        writer.write_all(data)?;
        writer.flush()?;
        Ok(())
    }

    fn select(&mut self, table: &str, with_rows: bool) -> Result<Rows> {
        self.flush_pending()?;
        match table {
            "_Tables" => {
                let columns = vec![special_column("Name", COL_STRING, 64, true)];
                let mut rows = Vec::new();
                if with_rows {
                    // In the order of the _Tables table (msi.dll returns it so).
                    for row in self.package()?.select_rows(Select::table("_Tables"))? {
                        if let Value::Str(name) = &row[0] {
                            if name != "_Tables" && name != "_Columns" {
                                rows.push(vec![Cell::Str(cstring(name)?)]);
                            }
                        }
                    }
                }
                Ok(Rows { columns, rows })
            }
            "_Streams" => {
                let columns =
                    vec![special_column("Name", COL_STRING, 62, true), special_column("Data", COL_BINARY, 0, false)];
                let mut rows = Vec::new();
                if with_rows {
                    let mut names: Vec<String> = self.package()?.streams().collect();
                    names.sort();
                    for name in names {
                        let c = cstring(&name)?;
                        rows.push(vec![Cell::Str(c.clone()), Cell::Stream(c)]);
                    }
                }
                Ok(Rows { columns, rows })
            }
            "_Storages" => {
                let columns =
                    vec![special_column("Name", COL_STRING, 62, true), special_column("Data", COL_BINARY, 0, false)];
                let mut rows = Vec::new();
                if with_rows && !self.created {
                    // The msi crate has no API for substorages (embedded transforms, nested packages); cfb reads them.
                    let comp = cfb::open(&self.path)?;
                    let mut names: Vec<String> =
                        comp.read_root_storage().filter(|e| e.is_storage()).map(|e| e.name().to_string()).collect();
                    names.sort();
                    for name in names {
                        rows.push(vec![Cell::Str(cstring(&name)?), Cell::Null]);
                    }
                }
                Ok(Rows { columns, rows })
            }
            _ => {
                let package = self.package()?;
                let def = package
                    .get_table(table)
                    .ok_or_else(|| Error::new(NOT_FOUND, format!("table {table} does not exist")))?;
                let columns = def.columns().iter().map(column_info).collect::<Result<Vec<_>>>()?;
                let key_indices = def.primary_key_indices();
                let mut rows = Vec::new();
                if with_rows {
                    let raw: Vec<Vec<Value>> = package
                        .select_rows(Select::table(table))?
                        .map(|row| (0..row.len()).map(|i| row[i].clone()).collect())
                        .collect();
                    for values in raw {
                        let mut cells = Vec::with_capacity(values.len());
                        for value in &values {
                            cells.push(match value {
                                Value::Null => Cell::Null,
                                Value::Int(i) => Cell::Int(*i),
                                Value::Str(s) => Cell::Str(cstring(s)?),
                                Value::Binary => {
                                    let keys: Vec<&Value> = key_indices.iter().map(|&i| &values[i]).collect();
                                    let name = binary_stream_name(table, &keys);
                                    if package.has_stream(&name) { Cell::Stream(cstring(&name)?) } else { Cell::Null }
                                }
                            });
                        }
                        rows.push(cells);
                    }
                }
                Ok(Rows { columns, rows })
            }
        }
    }

    fn read_stream(&mut self, name: &str) -> Result<Vec<u8>> {
        self.flush_pending()?;
        let mut data = Vec::new();
        self.package()?
            .read_stream(name)
            .map_err(|e| Error::new(NOT_FOUND, format!("cannot read the stream {name}: {e}")))?
            .read_to_end(&mut data)?;
        Ok(data)
    }

    fn summary_get(&mut self, property: u32) -> Result<(i32, i32, u64, Option<String>)> {
        let summary = self.package()?.summary_info();
        let int = |v: Option<i32>| v.map_or((VT_EMPTY, 0, 0, None), |i| (VT_I4, i, 0, None));
        let time = |v: Option<SystemTime>| v.map_or((VT_EMPTY, 0, 0, None), |t| (VT_FILETIME, 0, system_time_to_filetime(t), None));
        Ok(match property {
            1 => (VT_I2, summary.codepage().id(), 0, None),
            2..=9 | 18 => match summary.string_property(property) {
                Some(s) => (VT_LPSTR, 0, 0, Some(s.to_string())),
                None => (VT_EMPTY, 0, 0, None),
            },
            11 => time(summary.last_printed()),
            12 => time(summary.creation_time()),
            13 => time(summary.last_saved_time()),
            14 => int(summary.page_count()),
            15 => int(summary.word_count()),
            16 => int(summary.character_count()),
            19 => int(summary.doc_security()),
            _ => return Err(Error::unsupported(format!("summary information property {property}"))),
        })
    }

    fn summary_set(&mut self, property: u32, kind: i32, integer: i32, filetime: u64, text: Option<String>) -> Result<()> {
        self.flush_pending()?;
        let expected = match property {
            1 => VT_I2,
            2..=9 | 18 => VT_LPSTR,
            11..=13 => VT_FILETIME,
            14 | 15 | 16 | 19 => VT_I4,
            _ => return Err(Error::unsupported(format!("summary information property {property}"))),
        };
        if kind != expected {
            return Err(Error::invalid(format!("summary information property {property} has type {expected}, not {kind}")));
        }
        let summary = self.writable()?.summary_info_mut();
        match property {
            1 => summary.set_codepage(
                CodePage::from_id(integer)
                    .ok_or_else(|| Error::unsupported(format!("code page {integer} in the summary information")))?,
            ),
            2..=9 | 18 => summary.set_string_property(property, text.unwrap_or_default()),
            11 => summary.set_last_printed(filetime_to_system_time(filetime)),
            12 => summary.set_creation_time(filetime_to_system_time(filetime)),
            13 => summary.set_last_save_time(filetime_to_system_time(filetime)),
            14 => summary.set_page_count(integer),
            15 => summary.set_word_count(integer),
            16 => summary.set_character_count(integer),
            19 => summary.set_doc_security(integer),
            _ => unreachable!(),
        }
        Ok(())
    }

    fn commit(&mut self) -> Result<()> {
        self.flush_pending()?;
        self.writable()?.flush()?;
        self.committed = true;
        Ok(())
    }

    fn set_codepage(&mut self, codepage: i32) -> Result<()> {
        self.flush_pending()?;
        let cp = CodePage::from_id(codepage)
            .ok_or_else(|| Error::unsupported(format!("database code page {codepage} (the msi crate does not know it)")))?;
        self.writable()?.set_database_codepage(cp);
        Ok(())
    }
}

impl Drop for Database {
    fn drop(&mut self) {
        let discard = self.created && !self.committed;
        // Dropping the package writes what it buffered; a created database that was never committed is removed
        // afterwards, as msi.dll leaves nothing behind for it.
        let package = self.package.take();
        if self.broken.is_some() {
            std::mem::forget(package);
        } else {
            drop(package);
        }
        if discard {
            let _ = std::fs::remove_file(&self.path);
        }
    }
}

fn db_mut<'a>(db: *mut Database) -> Result<&'a mut Database> {
    if db.is_null() {
        return Err(Error::invalid("database is null"));
    }
    Ok(unsafe { &mut *db })
}

/// Runs an operation on a database; a panic leaves it marked unusable.
fn with_db(db: *mut Database, f: impl FnOnce(&mut Database) -> Result<()>) -> i32 {
    let code = guard(|| f(db_mut(db)?));
    if code == crate::PANIC && !db.is_null() {
        let message = unsafe { std::ffi::CStr::from_ptr(crate::kompoun_last_error()) }.to_string_lossy().into_owned();
        unsafe { &mut *db }.broken = Some(message);
    }
    code
}

#[no_mangle]
pub extern "C" fn kompoun_db_open(path: *const c_char, mode: i32, out: *mut *mut Database) -> i32 {
    guard(|| {
        if out.is_null() {
            return Err(Error::invalid("out is null"));
        }
        let db = Database::open(arg_str(path, "database path")?, mode)?;
        unsafe { *out = Box::into_raw(Box::new(db)) };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_db_close(db: *mut Database) {
    if !db.is_null() {
        let _ = guard(|| {
            drop(unsafe { Box::from_raw(db) });
            Ok(())
        });
    }
}

#[no_mangle]
pub extern "C" fn kompoun_db_commit(db: *mut Database) -> i32 {
    with_db(db, |d| d.commit())
}

#[no_mangle]
pub extern "C" fn kompoun_db_codepage(db: *mut Database, codepage: *mut i32) -> i32 {
    with_db(db, |d| {
        if codepage.is_null() {
            return Err(Error::invalid("codepage is null"));
        }
        let id = d.package()?.database_codepage().id();
        unsafe { *codepage = id };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_db_set_codepage(db: *mut Database, codepage: i32) -> i32 {
    with_db(db, |d| d.set_codepage(codepage))
}

#[no_mangle]
pub extern "C" fn kompoun_db_create_table(db: *mut Database, table: *const c_char, columns: *const CColumn, count: usize) -> i32 {
    with_db(db, |d| {
        let name = arg_str(table, "table name")?;
        if count == 0 || columns.is_null() {
            return Err(Error::invalid("a table needs columns"));
        }
        let mut defs = Vec::with_capacity(count);
        for c in unsafe { std::slice::from_raw_parts(columns, count) } {
            let mut b = Column::build(arg_str(c.name, "column name")?);
            if c.primary_key != 0 {
                b = b.primary_key();
            }
            if c.nullable != 0 {
                b = b.nullable();
            }
            if c.localizable != 0 {
                b = b.localizable();
            }
            defs.push(match c.kind {
                COL_INT16 => b.int16(),
                COL_INT32 => b.int32(),
                COL_STRING if c.width >= 0 && c.width <= 255 => b.string(c.width as usize),
                COL_BINARY => b.binary(),
                _ => return Err(Error::unsupported(format!("column type {} width {}", c.kind, c.width))),
            });
        }
        d.create_table(name, defs)
    })
}

#[no_mangle]
pub extern "C" fn kompoun_db_insert(db: *mut Database, table: *const c_char, cells: *const CCell, count: usize) -> i32 {
    with_db(db, |d| {
        let table = arg_str(table, "table name")?;
        if count > 0 && cells.is_null() {
            return Err(Error::invalid("cells is null"));
        }
        let cells = if count == 0 { &[][..] } else { unsafe { std::slice::from_raw_parts(cells, count) } };
        d.insert(table, cells)
    })
}

#[no_mangle]
pub extern "C" fn kompoun_db_select(db: *mut Database, table: *const c_char, with_rows: i32, out: *mut *mut Rows) -> i32 {
    with_db(db, |d| {
        if out.is_null() {
            return Err(Error::invalid("out is null"));
        }
        let rows = d.select(arg_str(table, "table name")?, with_rows != 0)?;
        unsafe { *out = Box::into_raw(Box::new(rows)) };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_rows_free(rows: *mut Rows) {
    if !rows.is_null() {
        drop(unsafe { Box::from_raw(rows) });
    }
}

#[no_mangle]
pub extern "C" fn kompoun_rows_column_count(rows: *const Rows) -> usize {
    if rows.is_null() { 0 } else { unsafe { &*rows }.columns.len() }
}

#[no_mangle]
pub extern "C" fn kompoun_rows_column(rows: *const Rows, index: usize, out: *mut CColumn) -> i32 {
    guard(|| {
        if rows.is_null() || out.is_null() {
            return Err(Error::invalid("rows or out is null"));
        }
        let c = unsafe { &*rows }.columns.get(index).ok_or_else(|| Error::invalid("column index out of range"))?;
        unsafe {
            *out = CColumn {
                name: c.name.as_ptr(),
                kind: c.kind,
                width: c.width,
                nullable: u8::from(c.nullable),
                localizable: u8::from(c.localizable),
                primary_key: u8::from(c.key),
            }
        };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_rows_count(rows: *const Rows) -> usize {
    if rows.is_null() { 0 } else { unsafe { &*rows }.rows.len() }
}

#[no_mangle]
pub extern "C" fn kompoun_rows_cell(rows: *const Rows, row: usize, column: usize, out: *mut CCell) -> i32 {
    guard(|| {
        if rows.is_null() || out.is_null() {
            return Err(Error::invalid("rows or out is null"));
        }
        let cell = unsafe { &*rows }
            .rows
            .get(row)
            .and_then(|r| r.get(column))
            .ok_or_else(|| Error::invalid("cell index out of range"))?;
        let (kind, integer, text) = match cell {
            Cell::Null => (CELL_NULL, 0, std::ptr::null()),
            Cell::Int(i) => (CELL_INT, *i, std::ptr::null()),
            Cell::Str(s) => (CELL_STRING, 0, s.as_ptr()),
            Cell::Stream(s) => (CELL_STREAM, 0, s.as_ptr()),
        };
        unsafe { *out = CCell { kind, integer, text } };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_db_read_stream(db: *mut Database, name: *const c_char, data: *mut *mut u8, length: *mut usize) -> i32 {
    with_db(db, |d| {
        let bytes = d.read_stream(arg_str(name, "stream name")?)?;
        give_bytes(bytes, data, length)
    })
}

#[no_mangle]
pub extern "C" fn kompoun_summary_get(db: *mut Database, property: u32, out: *mut CProperty) -> i32 {
    with_db(db, |d| {
        if out.is_null() {
            return Err(Error::invalid("out is null"));
        }
        let (kind, integer, filetime, text) = d.summary_get(property)?;
        let (mut ptr, mut len) = (std::ptr::null_mut(), 0usize);
        if let Some(text) = text {
            give_bytes(text.into_bytes(), &mut ptr, &mut len)?;
        }
        unsafe { *out = CProperty { kind, integer, filetime, text: ptr, text_length: len } };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_summary_set(db: *mut Database, property: u32, value: *const CProperty) -> i32 {
    with_db(db, |d| {
        if value.is_null() {
            return Err(Error::invalid("value is null"));
        }
        let v = unsafe { &*value };
        let text = if v.kind == VT_LPSTR {
            let bytes = arg_bytes(v.text, v.text_length)?;
            Some(String::from_utf8(bytes.to_vec()).map_err(|_| Error::invalid("summary text is not UTF-8"))?)
        } else {
            None
        };
        d.summary_set(property, v.kind, v.integer, v.filetime, text)
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    fn temp(name: &str) -> String {
        let dir = std::env::temp_dir().join(format!("kompoun-db-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        dir.join(name).to_str().unwrap().to_string()
    }

    fn cell_str(s: &CString) -> CCell {
        CCell { kind: CELL_STRING, integer: 0, text: s.as_ptr() }
    }

    #[test]
    fn create_insert_read() {
        let path = temp("a.msi");
        {
            let mut db = Database::open(&path, CREATE).unwrap();
            db.set_codepage(932).unwrap();
            db.create_table(
                "Property",
                vec![Column::build("Property").primary_key().string(72), Column::build("Value").localizable().string(0)],
            )
            .unwrap();
            let (k, v) = (CString::new("ProductName").unwrap(), CString::new("日本語").unwrap());
            db.insert("Property", &[cell_str(&k), cell_str(&v)]).unwrap();
            let e = db.insert("Property", &[cell_str(&k), cell_str(&v)]).unwrap_err();
            assert_eq!(e.code, EXISTS);
            db.summary_set(9, VT_LPSTR, 0, 0, Some("{AAAAAAAA-BBBB-CCCC-DDDD-EEEEEEEEEEEE}".into())).unwrap();
            db.summary_set(7, VT_LPSTR, 0, 0, Some("x64;1033".into())).unwrap();
            db.commit().unwrap();
        }
        let mut db = Database::open(&path, READ).unwrap();
        let rows = db.select("Property", true).unwrap();
        assert_eq!(rows.rows.len(), 1);
        match &rows.rows[0][1] {
            Cell::Str(s) => assert_eq!(s.to_str().unwrap(), "日本語"),
            _ => panic!("not a string"),
        }
        let tables = db.select("_Tables", true).unwrap();
        let names: Vec<String> = tables
            .rows
            .iter()
            .map(|r| match &r[0] {
                Cell::Str(s) => s.to_str().unwrap().to_string(),
                _ => String::new(),
            })
            .collect();
        assert!(names.contains(&"Property".to_string()) && names.contains(&"_Validation".to_string()), "{names:?}");
        assert_eq!(db.select("_Validation", true).unwrap().rows.len(), 0);
        assert_eq!(db.summary_get(7).unwrap().3.as_deref(), Some("x64;1033"));
        let mut cp = 0;
        assert_eq!(kompoun_db_codepage(&mut db, &mut cp), crate::OK);
        assert_eq!(cp, 932);
    }

    #[test]
    fn uncommitted_database_is_removed() {
        let path = temp("b.msi");
        drop(Database::open(&path, CREATE).unwrap());
        assert!(!std::path::Path::new(&path).exists());
    }

    #[test]
    fn filetime_round_trip() {
        for ft in [0u64, 116_444_736_000_000_000, 134_000_000_000_000_123] {
            assert_eq!(system_time_to_filetime(filetime_to_system_time(ft)), ft);
        }
    }
}
