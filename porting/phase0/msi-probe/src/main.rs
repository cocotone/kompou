//! Phase 0 probe for the rust backend.
//! Temporary: removed when Phase 0 is over.
//!
//!   msi-probe copy <in.msi> <out.msi> [--strict]   rewrite a package with the msi crate
//!   msi-probe list <in.msi>                        tables, row counts, streams, storages
//!   msi-probe dump <in.msi>                        every table, row, stream (hash) and summary property, sorted
//!   msi-probe strings <count> <out.msi>            write <count> distinct strings (limit, time)
//!   msi-probe validation <out.msi>                 _Validation rows the crate writes
//!   msi-probe codepage <id> <bestfitNNN.txt>       encoding_rs vs Microsoft's table (WC_NO_BEST_FIT_CHARS)
//!   msi-probe codepage-list <id>                   characters encoding_rs round-trips, as "U+XXXX hexbytes"
//!                                                  (the format of ../codepages/ic.c and winlist.py)

use msi::{CodePage, Column, ColumnType, Delete, Insert, Package, Select, Value};
use std::collections::{BTreeMap, BTreeSet};
use std::fs::File;
use std::io::{self, Read, Write};
use std::panic;
use std::time::Instant;

const SPECIAL: [&str; 3] = ["_Tables", "_Columns", "_Validation"];
const ORDER_TABLE: &str = "ProbeStringOrder";

/// The name of a table's stream in the compound file (the MSI name encoding, with the table prefix).
fn table_stream_name(name: &str) -> String {
    fn code(c: char) -> Option<u32> {
        match c {
            '0'..='9' => Some(c as u32 - '0' as u32),
            'A'..='Z' => Some(c as u32 - 'A' as u32 + 10),
            'a'..='z' => Some(c as u32 - 'a' as u32 + 36),
            '.' => Some(62),
            '_' => Some(63),
            _ => None,
        }
    }
    let chars: Vec<char> = name.chars().collect();
    let mut out = String::from('\u{4840}');
    let mut i = 0;
    while i < chars.len() {
        match (code(chars[i]), chars.get(i + 1).and_then(|&c| code(c))) {
            (Some(a), Some(b)) => { out.push(char::from_u32(0x3800 + a + (b << 6)).unwrap()); i += 2; }
            (Some(a), None) => { out.push(char::from_u32(0x4800 + a).unwrap()); i += 1; }
            (None, _) => { out.push(chars[i]); i += 1; }
        }
    }
    out
}

/// The strings of a package's pool in id order (entries with a zero refcount are skipped).
fn source_strings(path: &str) -> io::Result<Vec<String>> {
    let mut comp = cfb::open(path)?;
    let mut read = |name: &str| -> io::Result<Vec<u8>> {
        let mut v = Vec::new();
        comp.open_stream(format!("/{}", table_stream_name(name)))?.read_to_end(&mut v)?;
        Ok(v)
    };
    let (pool, data) = (read("_StringPool")?, read("_StringData")?);
    let id = (u32::from_le_bytes(pool[0..4].try_into().unwrap()) & 0x7fff_ffff) as i32;
    let encoding = match id {
        0 | 1252 => encoding_rs::WINDOWS_1252,
        65001 => encoding_rs::UTF_8,
        _ => encoding_for(id)?,
    };
    let (mut out, mut i, mut off) = (Vec::new(), 4, 0usize);
    while i + 4 <= pool.len() {
        let mut len = u16::from_le_bytes([pool[i], pool[i + 1]]) as usize;
        let refs = u16::from_le_bytes([pool[i + 2], pool[i + 3]]);
        i += 4;
        if len == 0 && refs != 0 {
            len = u32::from_le_bytes(pool[i..i + 4].try_into().unwrap()) as usize;
            i += 4;
        }
        if refs != 0 && len > 0 {
            out.push(encoding.decode_without_bom_handling(&data[off..off + len]).0.into_owned());
        }
        off += len;
    }
    Ok(out)
}

fn main() {
    let args: Vec<String> = std::env::args().skip(1).collect();
    let a: Vec<&str> = args.iter().map(String::as_str).collect();
    let result = match a.as_slice() {
        ["copy", src, dst] => copy(src, dst, false),
        ["copy", src, dst, "--strict"] => copy(src, dst, true),
        ["list", src] => list(src),
        ["dump", src] => dump(src),
        ["strings", n, dst] => strings(n.parse().expect("count"), dst),
        ["validation", dst] => validation(dst),
        ["codepage", id, table] => codepage(id.parse().expect("code page"), table),
        ["codepage-list", id] => codepage_list(id.parse().expect("code page")),
        _ => {
            eprintln!("usage: see the comment at the top of src/main.rs");
            std::process::exit(2);
        }
    };
    if let Err(e) = result {
        eprintln!("error: {e}");
        std::process::exit(1);
    }
}

/// Columns as the kompou port would create them: type, key, nullable and localizable only, so that the
/// crate does not check values on insert (msi.dll does not). `--strict` keeps the category, range,
/// key and enum data read from the source _Validation, which turns the crate's checks on.
fn loose(c: &Column) -> Column {
    let mut b = Column::build(c.name());
    if c.is_primary_key() {
        b = b.primary_key();
    }
    if c.is_nullable() {
        b = b.nullable();
    }
    if c.is_localizable() {
        b = b.localizable();
    }
    match c.coltype() {
        ColumnType::Int16 => b.int16(),
        ColumnType::Int32 => b.int32(),
        ColumnType::Str(n) => b.string(n),
        ColumnType::Binary => b.binary(),
    }
}

fn copy(src_path: &str, dst_path: &str, strict: bool) -> io::Result<()> {
    let t0 = Instant::now();
    let mut src = msi::open(src_path)?;
    let mut dst = Package::create(src.package_type(), rw(dst_path)?)?;
    dst.set_database_codepage(src.database_codepage());
    println!("codepage {}", src.database_codepage().id());

    // Summary information: every property kompou writes (Writer.cpp).
    {
        let s = src.summary_info();
        let (codepage, title, subject, author, keywords, comments) = (
            s.codepage(),
            s.title().map(String::from),
            s.subject().map(String::from),
            s.author().map(String::from),
            s.keywords(),
            s.comments().map(String::from),
        );
        let (arch, languages, last_saved_by, uuid) =
            (s.arch().map(String::from), s.languages(), s.last_saved_by().map(String::from), s.uuid());
        let (created, saved, pages, words, app, security) = (
            s.creation_time(),
            s.last_saved_time(),
            s.page_count(),
            s.word_count(),
            s.creating_application().map(String::from),
            s.doc_security(),
        );
        let d = dst.summary_info_mut();
        d.set_codepage(codepage);
        match title { Some(v) => d.set_title(v), None => d.clear_title() }
        if let Some(v) = subject { d.set_subject(v) }
        if let Some(v) = author { d.set_author(v) }
        if !keywords.is_empty() { d.set_keywords(&keywords) }
        if let Some(v) = comments { d.set_comments(v) }
        if let Some(v) = arch { d.set_arch(v) }
        d.set_languages(&languages);
        if let Some(v) = last_saved_by { d.set_last_saved_by(v) }
        if let Some(v) = uuid { d.set_uuid(v) }
        if let Some(v) = created { d.set_creation_time(v) }
        if let Some(v) = saved { d.set_last_save_time(v) }
        if let Some(v) = pages { d.set_page_count(v) }
        if let Some(v) = words { d.set_word_count(v) }
        if let Some(v) = app { d.set_creating_application(v) }
        if let Some(v) = security { d.set_doc_security(v) }
    }

    // The source's strings first, in its pool order. Windows Installer processes rows in table order,
    // which is the order of the key string ids, and ids follow the order strings are first added
    // (kompou adds them in its own order; copying table by table would not). A table holds them until
    // every table is copied, and is dropped at the end.
    let pool = source_strings(src_path)?;
    dst.create_table(
        ORDER_TABLE,
        vec![Column::build("Id").primary_key().int32(), Column::build("Value").nullable().string(0)],
    )?;
    let order_rows: Vec<Vec<Value>> =
        pool.into_iter().enumerate().map(|(i, s)| vec![Value::Int(i as i32), Value::Str(s)]).collect();
    dst.insert_rows(Insert::into(ORDER_TABLE).rows(order_rows))?;

    // Tables and rows. Row by row, so that every row the crate rejects is reported.
    let defs: Vec<(String, Vec<Column>)> = src
        .tables()
        .filter(|t| !SPECIAL.contains(&t.name()))
        .map(|t| (t.name().to_string(), t.columns().to_vec()))
        .collect();
    let mut rejected = 0usize;
    for (name, cols) in &defs {
        let cols: Vec<Column> = if strict { cols.clone() } else { cols.iter().map(loose).collect() };
        dst.create_table(name.clone(), cols)?;
        let rows: Vec<Vec<Value>> = src
            .select_rows(Select::table(name.as_str()))?
            .map(|r| (0..r.len()).map(|i| r[i].clone()).collect())
            .collect();
        for row in rows {
            if let Err(e) = dst.insert_rows(Insert::into(name.as_str()).row(row.clone())) {
                rejected += 1;
                println!("REJECTED {name} {row:?}: {e}");
            }
        }
    }

    // _Validation: replace what the crate generated with the source rows (the port writes kompou' own).
    if !strict && src.has_table("_Validation") {
        let rows: Vec<Vec<Value>> = src
            .select_rows(Select::table("_Validation"))?
            .map(|r| (0..r.len()).map(|i| r[i].clone()).collect())
            .collect();
        dst.delete_rows(Delete::from("_Validation"))?;
        for row in rows {
            if let Err(e) = dst.insert_rows(Insert::into("_Validation").row(row.clone())) {
                rejected += 1;
                println!("REJECTED _Validation {row:?}: {e}");
            }
        }
    }

    dst.drop_table(ORDER_TABLE)?;

    // Streams (_Streams entries and OBJECT column data), copied under the same names.
    let names: Vec<String> = src.streams().collect();
    for name in &names {
        let mut data = Vec::new();
        src.read_stream(name)?.read_to_end(&mut data)?;
        dst.write_stream(name)?.write_all(&data)?;
    }
    println!("streams {}", names.len());
    dst.flush()?;
    drop(dst);
    drop(src);

    // Substorages (embedded transforms, nested installs) are not in the msi crate API: copy them with cfb.
    let storages = copy_storages(src_path, dst_path)?;
    println!("storages {storages}");
    println!("tables {} rejected-rows {} time {:?}", defs.len(), rejected, t0.elapsed());
    if rejected > 0 {
        std::process::exit(3);
    }
    Ok(())
}

fn copy_storages(src_path: &str, dst_path: &str) -> io::Result<usize> {
    let mut src = cfb::open(src_path)?;
    let roots: Vec<String> = src
        .read_root_storage()
        .filter(|e| e.is_storage())
        .map(|e| e.name().to_string())
        .collect();
    if roots.is_empty() {
        return Ok(0);
    }
    let mut dst = cfb::open_rw(dst_path)?;
    for root in &roots {
        let entries: Vec<(String, bool)> = src
            .walk_storage(format!("/{root}"))?
            .map(|e| (e.path().to_string_lossy().into_owned(), e.is_storage()))
            .collect();
        for (path, is_storage) in entries {
            if is_storage {
                dst.create_storage(&path)?;
            } else {
                let mut data = Vec::new();
                src.open_stream(&path)?.read_to_end(&mut data)?;
                dst.create_stream(&path)?.write_all(&data)?;
            }
        }
    }
    dst.flush()?;
    Ok(roots.len())
}

fn list(src_path: &str) -> io::Result<()> {
    let mut src = msi::open(src_path)?;
    println!("codepage {} summary-codepage {}", src.database_codepage().id(), src.summary_info().codepage().id());
    let names: Vec<String> = src.tables().map(|t| t.name().to_string()).collect();
    for name in names {
        let n = src.select_rows(Select::table(name.as_str()))?.count();
        let cols: Vec<String> = src
            .get_table(&name)
            .unwrap()
            .columns()
            .iter()
            .map(|c| format!("{}:{:?}{}", c.name(), c.coltype(), c.category().map(|k| format!("/{k}")).unwrap_or_default()))
            .collect();
        println!("table {name} rows {n} [{}]", cols.join(", "));
    }
    for s in src.streams() {
        println!("stream {s:?}");
    }
    drop(src);
    let comp = cfb::open(src_path)?;
    for e in comp.read_root_storage().filter(|e| e.is_storage()) {
        println!("storage {:?}", e.name());
    }
    Ok(())
}

fn strings(count: usize, dst_path: &str) -> io::Result<()> {
    let t0 = Instant::now();
    let result = panic::catch_unwind(|| -> io::Result<()> {
        let mut dst = Package::create(msi::PackageType::Installer, rw(dst_path)?)?;
        dst.create_table("Big", vec![Column::build("Key").primary_key().string(72), Column::build("Value").string(0)])?;
        let rows: Vec<Vec<Value>> =
            (0..count / 2).map(|i| vec![Value::Str(format!("k{i}")), Value::Str(format!("v{i}"))]).collect();
        dst.insert_rows(Insert::into("Big").rows(rows))?;
        dst.flush()
    });
    match result {
        Ok(r) => {
            r?;
            println!("strings {count}: ok in {:?}", t0.elapsed());
            let mut p = msi::open(dst_path)?;
            println!("read back rows {}", p.select_rows(Select::table("Big"))?.count());
        }
        Err(_) => println!("strings {count}: PANIC after {:?}", t0.elapsed()),
    }
    Ok(())
}

fn validation(dst_path: &str) -> io::Result<()> {
    let mut dst = Package::create(msi::PackageType::Installer, rw(dst_path)?)?;
    dst.create_table(
        "Component",
        vec![
            Column::build("Component").primary_key().id_string(72),
            Column::build("ComponentId").nullable().category(msi::Category::Guid).string(38),
        ],
    )?;
    // msi.dll does not check categories on insert; the crate does.
    let r = dst.insert_rows(Insert::into("Component").row(vec![Value::from("c1"), Value::from("not-a-guid")]));
    println!("insert of a non-GUID into a Guid column: {r:?}");
    let r = dst.insert_rows(
        Insert::into("Component").row(vec![Value::from("c2"), Value::from("{0d6f2b8e-9a1c-4c1e-8d3b-1f2e3d4c5b6a}")]),
    );
    println!("insert of a lower-case GUID: {r:?}");
    dst.flush()?;
    for row in dst.select_rows(Select::table("_Validation"))? {
        let cells: Vec<String> = (0..row.len()).map(|i| format!("{}", row[i])).collect();
        println!("_Validation {}", cells.join(" | "));
    }
    Ok(())
}

/// Compares encoding_rs (what the msi crate uses) with Microsoft's table for the code page
/// (unicode.org WindowsBestFit/bestfitNNN.txt). Windows with WC_NO_BEST_FIT_CHARS accepts a
/// character only when it round-trips: WCTABLE maps it to bytes and MBTABLE/DBCSTABLE map those
/// bytes back to the same character.
fn codepage(id: i32, table_path: &str) -> io::Result<()> {
    let cp = CodePage::from_id(id);
    println!("msi crate CodePage::from_id({id}) = {:?}", cp.map(|c| c.name().to_string()));
    let encoding = encoding_for(id)?;
    println!("encoding_rs {}", encoding.name());

    // The DBCS tables have bytes that are not UTF-8 in their comments.
    let mut raw = Vec::new();
    File::open(table_path)?.read_to_end(&mut raw)?;
    let text = String::from_utf8_lossy(&raw).into_owned();
    let (mb, wc) = parse_bestfit(&text);
    // Windows: the characters that round-trip, and their bytes.
    let mut windows = BTreeMap::<u32, Vec<u8>>::new();
    for (&u, bytes) in &wc {
        if mb.get(bytes) == Some(&u) {
            windows.insert(u, bytes.clone());
        }
    }
    let ours = round_trip(encoding);
    windows.retain(|&u, _| u >= 0x80);
    let only_windows: BTreeSet<u32> = windows.keys().filter(|u| !ours.contains_key(u)).copied().collect();
    let only_ours: BTreeSet<u32> = ours.keys().filter(|u| !windows.contains_key(u)).copied().collect();
    let different: Vec<u32> = windows.iter().filter(|(u, b)| ours.get(u).is_some_and(|o| o != *b)).map(|(u, _)| *u).collect();
    let pua = |u: &u32| (0xE000..=0xF8FF).contains(u);
    let no_pua = |set: &BTreeSet<u32>| -> BTreeSet<u32> { set.iter().filter(|u| !pua(u)).copied().collect() };
    let (w, o) = (no_pua(&only_windows), no_pua(&only_ours));
    println!("outside the private use area: only Windows {} {}, only encoding_rs {} {}", w.len(), sample(&w), o.len(), sample(&o));
    println!("windows round-trip chars (>= U+0080): {}", windows.len());
    println!("encoding_rs round-trip chars (>= U+0080): {}", ours.len());
    println!("only Windows accepts: {} {}", only_windows.len(), sample(&only_windows));
    println!("only encoding_rs accepts: {} {}", only_ours.len(), sample(&only_ours));
    println!("both accept, different bytes: {} {}", different.len(), sample(&different.iter().copied().collect()));
    Ok(())
}

fn sample(set: &BTreeSet<u32>) -> String {
    let v: Vec<String> = set.iter().take(12).map(|u| format!("U+{u:04X}")).collect();
    if v.is_empty() { String::new() } else { format!("[{}{}]", v.join(" "), if set.len() > 12 { " ..." } else { "" }) }
}

/// MBTABLE + DBCSTABLE (bytes -> char) and WCTABLE (char -> bytes) of a bestfit file.
/// A DBCSTABLE's lead byte is in its comment ("DBCSTABLE 189 ;LeadByte = 0x81").
fn parse_bestfit(text: &str) -> (BTreeMap<Vec<u8>, u32>, BTreeMap<u32, Vec<u8>>) {
    let mut mb = BTreeMap::new();
    let mut wc = BTreeMap::new();
    let mut section = "";
    let mut lead = 0u8;
    let hex = |s: &str| u32::from_str_radix(s.trim_start_matches("0x").trim_start_matches("0X"), 16).ok();
    for raw in text.lines() {
        let upper = raw.trim().to_ascii_uppercase();
        let keyword = upper.split_whitespace().next().unwrap_or("");
        match keyword {
            "MBTABLE" => { section = "mb"; continue; }
            "WCTABLE" => { section = "wc"; continue; }
            "DBCSTABLE" => {
                section = "dbcs";
                lead = upper.split("0X").nth(1).and_then(|h| u8::from_str_radix(h.get(0..2)?, 16).ok()).unwrap_or(0);
                continue;
            }
            "CODEPAGE" | "CPINFO" | "DBCSRANGE" | "ENDCODEPAGE" => { section = ""; continue; }
            _ => {}
        }
        // "0xe0 0xfc ;Lead Byte Range" lines of DBCSRANGE can sit between the DBCSTABLEs.
        if upper.contains("LEAD BYTE RANGE") { section = ""; continue; }
        let line = raw.split(';').next().unwrap_or("").trim();
        let f: Vec<&str> = line.split_whitespace().collect();
        if f.len() < 2 { continue; }
        let (Some(a), Some(b)) = (hex(f[0]), hex(f[1])) else { continue };
        match section {
            "mb" => { mb.insert(vec![a as u8], b); }
            "dbcs" => { mb.insert(vec![lead, a as u8], b); }
            "wc" => {
                let bytes = if b > 0xFF { vec![(b >> 8) as u8, b as u8] } else { vec![b as u8] };
                wc.insert(a, bytes);
            }
            _ => {}
        }
    }
    (mb, wc)
}

/// cfb reads back what it writes, so the output must be open for reading too.
fn rw(path: &str) -> io::Result<File> {
    std::fs::OpenOptions::new().read(true).write(true).create(true).truncate(true).open(path)
}

/// Deterministic text dump for comparing two packages (rows sorted, streams as size and FNV-1a hash).
fn dump(src_path: &str) -> io::Result<()> {
    let mut src = msi::open(src_path)?;
    let s = src.summary_info();
    println!("summary codepage={} title={:?} subject={:?} author={:?} keywords={:?} comments={:?}", s.codepage().id(),
        s.title(), s.subject(), s.author(), s.keywords(), s.comments());
    println!("summary arch={:?} languages={:?} last_saved_by={:?} uuid={:?} created={:?} saved={:?}", s.arch(),
        s.languages().iter().map(|l| l.tag().to_string()).collect::<Vec<_>>(), s.last_saved_by(), s.uuid(),
        s.creation_time(), s.last_saved_time());
    println!("summary pages={:?} words={:?} app={:?} security={:?}", s.page_count(), s.word_count(),
        s.creating_application(), s.doc_security());
    println!("database codepage={}", src.database_codepage().id());
    let names: Vec<String> = src.tables().map(|t| t.name().to_string()).filter(|n| !SPECIAL[..2].contains(&n.as_str())).collect();
    for name in names {
        let cols: Vec<String> = src.get_table(&name).unwrap().columns().iter()
            .map(|c| format!("{}:{:?}{}{}{}", c.name(), c.coltype(), if c.is_primary_key() { ":key" } else { "" },
                if c.is_nullable() { ":null" } else { "" }, if c.is_localizable() { ":loc" } else { "" }))
            .collect();
        println!("table {name} [{}]", cols.join(", "));
        let mut rows: Vec<String> = src.select_rows(Select::table(name.as_str()))?
            .map(|r| (0..r.len()).map(|i| format!("{}", r[i])).collect::<Vec<_>>().join(" | "))
            .collect();
        rows.sort();
        for r in rows {
            println!("  {r}");
        }
    }
    let mut streams: Vec<String> = src.streams().collect();
    streams.sort();
    for name in streams {
        let mut data = Vec::new();
        src.read_stream(&name)?.read_to_end(&mut data)?;
        let mut h: u64 = 0xcbf29ce484222325;
        for b in &data {
            h = (h ^ u64::from(*b)).wrapping_mul(0x100000001b3);
        }
        println!("stream {name:?} {} {h:016x}", data.len());
    }
    Ok(())
}

/// The encoding the msi crate uses for a code page.
fn encoding_for(id: i32) -> io::Result<&'static encoding_rs::Encoding> {
    Ok(match id {
        874 => encoding_rs::WINDOWS_874,
        932 => encoding_rs::SHIFT_JIS,
        936 => encoding_rs::GBK,
        949 => encoding_rs::EUC_KR,
        950 => encoding_rs::BIG5,
        1250..=1258 => encoding_rs::Encoding::for_label(format!("windows-{id}").as_bytes()).unwrap(),
        _ => return Err(io::Error::other("unsupported code page")),
    })
}

/// Every BMP scalar value >= U+0080 that encodes without replacement and decodes back.
fn round_trip(encoding: &'static encoding_rs::Encoding) -> BTreeMap<u32, Vec<u8>> {
    let mut out = BTreeMap::new();
    for u in 0x80u32..=0xFFFF {
        let Some(c) = char::from_u32(u) else { continue };
        let s = c.to_string();
        let (bytes, _, had_errors) = encoding.encode(&s);
        if had_errors {
            continue;
        }
        let (back, bad) = encoding.decode_without_bom_handling(&bytes);
        if !bad && back == s {
            out.insert(u, bytes.into_owned());
        }
    }
    out
}

fn codepage_list(id: i32) -> io::Result<()> {
    for (u, bytes) in round_trip(encoding_for(id)?) {
        let hex: String = bytes.iter().map(|b| format!("{b:02x}")).collect();
        println!("U+{u:04X} {hex}");
    }
    Ok(())
}
