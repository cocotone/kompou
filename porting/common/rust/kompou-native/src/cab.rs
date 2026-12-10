//! Cabinets with the cab crate: writing (none, MSZIP) for FCI and reading for FDI.

use crate::{arg_str, guard, Error, Result};
use cab::{Cabinet, CabinetBuilder, CompressionType};
use std::ffi::{c_char, c_void, CString};
use std::fs::File;
use std::io::{self, BufReader, BufWriter, Read};

const NONE: i32 = 0;
const MSZIP: i32 = 1;

// File attributes as FCI / FDI pass them (_A_* of <io.h>, plus the cabinet's UTF-8 name flag).
const A_RDONLY: u16 = 0x01;
const A_HIDDEN: u16 = 0x02;
const A_SYSTEM: u16 = 0x04;
const A_ARCH: u16 = 0x20;
const A_EXEC: u16 = 0x40;
const A_NAME_IS_UTF: u16 = 0x80;

#[repr(C)]
pub struct CabFile {
    source_path: *const c_char,
    name: *const c_char,
    compression: i32,
    dos_date: u16,
    dos_time: u16,
    attributes: u16,
}

#[repr(C)]
pub struct CabEntry {
    name: *const c_char,
    size: u32,
    dos_date: u16,
    dos_time: u16,
    attributes: u16,
    folder: u16,
}

pub struct Cab {
    cabinet: Cabinet<BufReader<File>>,
    entries: Vec<Entry>,
}

struct Entry {
    name: String,
    c_name: CString,
    size: u32,
    date: u16,
    time: u16,
    attributes: u16,
    folder: u16,
    quantum: bool,
}

fn datetime_from_dos(date: u16, time: u16) -> Result<time::PrimitiveDateTime> {
    let bad = || Error::invalid(format!("invalid DOS date/time {date:#06x} {time:#06x}"));
    let month = time::Month::try_from(((date >> 5) & 0x0f) as u8).map_err(|_| bad())?;
    let day = time::Date::from_calendar_date(1980 + i32::from(date >> 9), month, (date & 0x1f) as u8).map_err(|_| bad())?;
    let clock = time::Time::from_hms((time >> 11) as u8, ((time >> 5) & 0x3f) as u8, 2 * (time & 0x1f) as u8)
        .map_err(|_| bad())?;
    Ok(time::PrimitiveDateTime::new(day, clock))
}

fn dos_from_datetime(dt: time::PrimitiveDateTime) -> (u16, u16) {
    let date = (((dt.year() - 1980) as u16) << 9) | ((dt.month() as u16) << 5) | u16::from(dt.day());
    let time = (u16::from(dt.hour()) << 11) | (u16::from(dt.minute()) << 5) | (u16::from(dt.second()) / 2);
    (date, time)
}

struct Source {
    path: String,
    name: String,
    compression: CompressionType,
    datetime: time::PrimitiveDateTime,
    attributes: u16,
}

fn create(path: &str, sources: &[Source]) -> Result<()> {
    let mut builder = CabinetBuilder::new();
    let mut i = 0;
    while i < sources.len() {
        // One folder per run of files with the same compression (as cabinet.dll with no folder threshold).
        let folder = builder.add_folder(sources[i].compression);
        let compression = sources[i].compression;
        while i < sources.len() && sources[i].compression == compression {
            let s = &sources[i];
            let file = folder.add_file(s.name.clone());
            file.set_datetime(s.datetime);
            file.set_is_read_only(s.attributes & A_RDONLY != 0);
            file.set_is_hidden(s.attributes & A_HIDDEN != 0);
            file.set_is_system(s.attributes & A_SYSTEM != 0);
            file.set_is_archive(s.attributes & A_ARCH != 0);
            file.set_is_exec(s.attributes & A_EXEC != 0);
            i += 1;
        }
    }
    let out = BufWriter::new(File::create(path)?);
    let mut writer = builder.build(out)?;
    let mut index = 0;
    while let Some(mut file_writer) = writer.next_file()? {
        let source = &sources[index];
        let mut input = File::open(&source.path)
            .map_err(|e| Error::new(crate::IO, format!("cannot read {}: {e}", source.path)))?;
        io::copy(&mut input, &mut file_writer)?;
        index += 1;
    }
    let mut out = writer.finish()?;
    io::Write::flush(&mut out)?;
    Ok(())
}

#[no_mangle]
pub extern "C" fn kompoun_cab_create(cab_path: *const c_char, files: *const CabFile, count: usize) -> i32 {
    guard(|| {
        let path = arg_str(cab_path, "cabinet path")?;
        if count > 0 && files.is_null() {
            return Err(Error::invalid("files is null"));
        }
        let files = if count == 0 { &[][..] } else { unsafe { std::slice::from_raw_parts(files, count) } };
        let mut sources = Vec::with_capacity(count);
        for f in files {
            let compression = match f.compression {
                NONE => CompressionType::None,
                MSZIP => CompressionType::MsZip,
                other => return Err(Error::unsupported(format!("cabinet compression {other} (only none and MSZIP can be written)"))),
            };
            if f.attributes & !(A_RDONLY | A_HIDDEN | A_SYSTEM | A_ARCH | A_EXEC | A_NAME_IS_UTF) != 0 {
                return Err(Error::invalid(format!("file attributes {:#x}", f.attributes)));
            }
            sources.push(Source {
                path: arg_str(f.source_path, "source path")?.to_string(),
                name: arg_str(f.name, "name in the cabinet")?.to_string(),
                compression,
                datetime: datetime_from_dos(f.dos_date, f.dos_time)?,
                attributes: f.attributes,
            });
        }
        let result = create(path, &sources);
        if result.is_err() {
            let _ = std::fs::remove_file(path);
        }
        result
    })
}

fn open(path: &str) -> Result<Cab> {
    let file = File::open(path).map_err(|e| Error::new(crate::NOT_FOUND, format!("cannot open {path}: {e}")))?;
    let cabinet = Cabinet::new(BufReader::new(file)).map_err(|e| Error::invalid(format!("{path} is not a cabinet: {e}")))?;
    let mut entries = Vec::new();
    for (index, folder) in cabinet.folder_entries().enumerate() {
        let quantum = matches!(folder.compression_type(), CompressionType::Quantum(_, _));
        for file in folder.file_entries() {
            let (date, time) = file.datetime().map(dos_from_datetime).unwrap_or((0, 0));
            let mut attributes = 0;
            for (set, bit) in [
                (file.is_read_only(), A_RDONLY),
                (file.is_hidden(), A_HIDDEN),
                (file.is_system(), A_SYSTEM),
                (file.is_archive(), A_ARCH),
                (file.is_exec(), A_EXEC),
                (file.is_name_utf(), A_NAME_IS_UTF),
            ] {
                if set {
                    attributes |= bit;
                }
            }
            entries.push(Entry {
                name: file.name().to_string(),
                c_name: CString::new(file.name()).map_err(|_| Error::invalid("a file name contains NUL"))?,
                size: file.uncompressed_size(),
                date,
                time,
                attributes,
                folder: index as u16,
                quantum,
            });
        }
    }
    Ok(Cab { cabinet, entries })
}

#[no_mangle]
pub extern "C" fn kompoun_cab_open(path: *const c_char, out: *mut *mut Cab) -> i32 {
    guard(|| {
        if out.is_null() {
            return Err(Error::invalid("out is null"));
        }
        let cab = open(arg_str(path, "cabinet path")?)?;
        unsafe { *out = Box::into_raw(Box::new(cab)) };
        Ok(())
    })
}

#[no_mangle]
pub extern "C" fn kompoun_cab_close(cab: *mut Cab) {
    if !cab.is_null() {
        drop(unsafe { Box::from_raw(cab) });
    }
}

#[no_mangle]
pub extern "C" fn kompoun_cab_count(cab: *const Cab) -> usize {
    if cab.is_null() {
        0
    } else {
        unsafe { &*cab }.entries.len()
    }
}

#[no_mangle]
pub extern "C" fn kompoun_cab_entry(cab: *const Cab, index: usize, out: *mut CabEntry) -> i32 {
    guard(|| {
        if cab.is_null() || out.is_null() {
            return Err(Error::invalid("cabinet or out is null"));
        }
        let e = unsafe { &*cab }.entries.get(index).ok_or_else(|| Error::invalid("entry index out of range"))?;
        unsafe {
            *out = CabEntry {
                name: e.c_name.as_ptr(),
                size: e.size,
                dos_date: e.date,
                dos_time: e.time,
                attributes: e.attributes,
                folder: e.folder,
            }
        };
        Ok(())
    })
}

pub type Sink = extern "C" fn(context: *mut c_void, data: *const u8, length: usize) -> i32;

#[no_mangle]
pub extern "C" fn kompoun_cab_read(cab: *mut Cab, index: usize, sink: Option<Sink>, context: *mut c_void) -> i32 {
    guard(|| {
        if cab.is_null() {
            return Err(Error::invalid("cabinet is null"));
        }
        let sink = sink.ok_or_else(|| Error::invalid("sink is null"))?;
        let cab = unsafe { &mut *cab };
        let entry = cab.entries.get(index).ok_or_else(|| Error::invalid("entry index out of range"))?;
        if entry.quantum {
            return Err(Error::unsupported(format!(
                "{} is Quantum-compressed, which the rust backend cannot read (cab crate)",
                entry.name
            )));
        }
        let name = entry.name.clone();
        let mut reader = cab.cabinet.read_file(&name)?;
        let mut buffer = vec![0u8; 64 * 1024];
        loop {
            let n = reader.read(&mut buffer)?;
            if n == 0 {
                return Ok(());
            }
            if sink(context, buffer.as_ptr(), n) != 0 {
                return Err(Error::new(crate::IO, format!("writing {name} failed")));
            }
        }
    })
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn dos_date_round_trip() {
        let dt = datetime_from_dos(0x5a88, 0x6c2e).unwrap();
        assert_eq!(dos_from_datetime(dt), (0x5a88, 0x6c2e));
        assert!(datetime_from_dos(0x5a80, 0).is_err()); // day 0
    }

    #[test]
    fn write_and_read() {
        let dir = std::env::temp_dir().join(format!("kompoun-cab-test-{}", std::process::id()));
        std::fs::create_dir_all(&dir).unwrap();
        let a = dir.join("a.txt");
        let b = dir.join("b.bin");
        std::fs::write(&a, b"hello cabinet").unwrap();
        std::fs::write(&b, vec![7u8; 100_000]).unwrap();
        let cab_path = dir.join("t.cab");
        let sources = vec![
            Source {
                path: a.to_str().unwrap().into(),
                name: "a.txt".into(),
                compression: CompressionType::MsZip,
                datetime: datetime_from_dos(0x5a88, 0x6c2e).unwrap(),
                attributes: A_ARCH | A_RDONLY,
            },
            Source {
                path: b.to_str().unwrap().into(),
                name: "b.bin".into(),
                compression: CompressionType::None,
                datetime: datetime_from_dos(0x5a88, 0x6c2e).unwrap(),
                attributes: A_ARCH,
            },
        ];
        create(cab_path.to_str().unwrap(), &sources).unwrap();
        let mut cab = open(cab_path.to_str().unwrap()).unwrap();
        assert_eq!(cab.entries.len(), 2);
        assert_eq!(cab.entries[0].name, "a.txt");
        assert_eq!(cab.entries[0].attributes, A_ARCH | A_RDONLY);
        assert_eq!((cab.entries[0].date, cab.entries[0].time), (0x5a88, 0x6c2e));
        assert_eq!(cab.entries[1].folder, 1);
        let mut data = Vec::new();
        cab.cabinet.read_file("b.bin").unwrap().read_to_end(&mut data).unwrap();
        assert_eq!(data, vec![7u8; 100_000]);
        std::fs::remove_dir_all(&dir).unwrap();
    }
}
