//! Reads a .pkg that kompou wrote, with a reader of its own (apple-flat-package, from
//! apple-platform-rs), and writes what it finds for the CI jobs to compare (.github/workflows/macos-pkg.yml):
//!
//!   <out>/Distribution.txt              the parsed Distribution
//!   <out>/<identifier>.info.txt         the parsed PackageInfo of each component package
//!   <out>/<identifier>.payload.txt      the Payload as lsbom prints a Bom: "path mode uid/gid" for folders,
//!                                       "path mode uid/gid size cksum" for files, sorted; for a symbolic link with
//!                                       its target at the end
//!   <out>/<identifier>.scripts.txt      the Scripts, the same way
//!
//! It fails when the archive, the Distribution or a PackageInfo cannot be read, when the Distribution and
//! the component packages do not refer to each other, or when a Payload has another number of entries
//! than its PackageInfo says. Not part of Kompou: a test tool, built only in CI.
//!
//!   kompou-pkg-reader <package.pkg> <out folder>

use apple_flat_package::{distribution::Distribution, PkgReader};
use std::{collections::BTreeSet, env, error::Error, fs, io::Read, path::Path};

/// The CRC of POSIX `cksum`, which a Bom records for each file.
fn cksum(data: &[u8]) -> u32 {
    fn step(crc: u32, byte: u8) -> u32 {
        let mut c = crc ^ (u32::from(byte) << 24);
        for _ in 0..8 {
            c = if c & 0x8000_0000 != 0 { (c << 1) ^ 0x04C1_1DB7 } else { c << 1 };
        }
        c
    }
    let mut crc = data.iter().fold(0u32, |c, &b| step(c, b));
    let mut n = data.len() as u64;
    while n != 0 {
        crc = step(crc, (n & 0xFF) as u8);
        n >>= 8;
    }
    !crc
}

/// The entries of a cpio archive as lsbom lines, sorted, without the trailer.
fn listing(mut reader: apple_flat_package::component_package::CpioReader) -> Result<Vec<String>, Box<dyn Error>> {
    let mut lines = vec![];
    while let Some(header) = reader.next() {
        let header = header?;
        let mut data = vec![];
        reader.read_to_end(&mut data)?;
        if header.name() == "TRAILER!!!" {
            continue;
        }
        if data.len() as u64 != header.file_size() {
            return Err(format!("{}: {} bytes of data, the header says {}", header.name(), data.len(), header.file_size()).into());
        }
        let mode = header.mode();
        let owner = format!("{}/{}", header.uid(), header.gid());
        if mode & 0o170000 == 0o040000 {
            lines.push(format!("{}\t{:o}\t{}", header.name(), mode, owner));
        } else if mode & 0o170000 == 0o120000 {
            let target = String::from_utf8(data.clone())?;
            lines.push(format!("{}\t{:o}\t{}\t{}\t{}\t{}", header.name(), mode, owner, data.len(), cksum(&data), target));
        } else {
            lines.push(format!("{}\t{:o}\t{}\t{}\t{}", header.name(), mode, owner, data.len(), cksum(&data)));
        }
    }
    lines.sort();
    Ok(lines)
}

fn run(pkg_path: &str, out: &Path) -> Result<(), Box<dyn Error>> {
    fs::create_dir_all(out)?;
    let mut pkg = PkgReader::new(fs::File::open(pkg_path)?)?;
    let xml = PkgReader::new(fs::File::open(pkg_path)?)?
        .into_inner()
        .get_file_data_from_path("Distribution")?
        .ok_or("there is no Distribution: not a product archive")?;
    let xml = String::from_utf8(xml)?;
    // apple-flat-package 0.20 wants a script attribute on <volume-check>, which productbuild does not
    // write either (and which would be a JavaScript expression), so the element is read here by hand.
    let (xml, volume_check) = match (xml.find("<volume-check"), xml.find("</volume-check>")) {
        (Some(begin), Some(end)) => {
            let end = end + "</volume-check>".len();
            (format!("{}{}", &xml[..begin], &xml[end..]), xml[begin..end].to_string())
        }
        _ => (xml, String::new()),
    };
    // The script of <installation-check> is a JavaScript expression as well, where it wants true or false: isNotOlder(), a
    // function in the <script>, refuses an older package. The element is left out here.
    let installation_check = "<installation-check script=\"isNotOlder()\"/>";
    if xml.contains(installation_check) && !xml.contains("function isNotOlder(") {
        return Err("<installation-check> calls isNotOlder, which the Distribution does not have".into());
    }
    let xml = xml.replace(installation_check, "");
    // It also wants true or false for start_selected and selected, which are JavaScript expressions:
    // startSelected(<by default>), selectedWith([<ids>]), allSelected([<ids>]) and leftOut(<id>, [<ids>]), functions in the
    // <script> of the Distribution. The first is read here as what it is by default, the others are left out.
    let mut plain = xml.replace("\"startSelected(true)\"", "\"true\"").replace("\"startSelected(false)\"", "\"false\"");
    for function in ["startSelected", "selectedWith", "allSelected", "leftOut"] {
        if xml.contains(&format!("=\"{function}(")) && !xml.contains(&format!("function {function}(")) {
            return Err(format!("a choice calls {function}, which the Distribution does not have").into());
        }
    }
    for function in ["selectedWith(", "allSelected(", "leftOut("] {
        while let Some(start) = plain.find(&format!(" selected=\"{function}")) {
            let end = plain[start..].find("])\"").ok_or_else(|| format!("{function} without an end"))?;
            plain.replace_range(start..start + end + 3, "");
        }
    }
    let dist = Distribution::from_xml(&plain)?;
    fs::write(out.join("Distribution.txt"), format!("{dist:#?}\n{volume_check}\n"))?;
    let title = dist.title.as_ref().map(|t| t.title.clone()).unwrap_or_default();
    println!("{pkg_path}: \"{title}\", {} choices, {} pkg-refs", dist.choice.len(), dist.pkg_ref.len());

    // The pkg-refs with a version are the ones that name a component package ("#Main.pkg").
    let referred: BTreeSet<String> = dist.pkg_ref.iter().filter(|r| r.version.is_some()).map(|r| r.id.clone()).collect();
    let mut found = BTreeSet::new();
    for component in pkg.component_packages()? {
        let info = component.package_info().ok_or("a component package without PackageInfo")?;
        let id = info.identifier.clone();
        fs::write(out.join(format!("{id}.info.txt")), format!("{info:#?}\n"))?;
        let mut entries = 0;
        if let Some(payload) = component.payload_reader()? {
            let lines = listing(payload)?;
            entries = lines.len() as u64;
            fs::write(out.join(format!("{id}.payload.txt")), lines.join("\n") + "\n")?;
            if component.bom().is_none() {
                return Err(format!("{id}: a Payload without a Bom").into());
            }
        }
        let declared = info.payload.as_ref().map(|p| p.number_of_files).unwrap_or(0);
        if entries != declared {
            return Err(format!("{id}: {entries} entries in the Payload, PackageInfo says {declared}").into());
        }
        if let Some(scripts) = component.scripts_reader()? {
            fs::write(out.join(format!("{id}.scripts.txt")), listing(scripts)?.join("\n") + "\n")?;
        }
        println!(
            "  {id} {} install-location {} auth {}: {entries} payload entries",
            info.version,
            info.install_location.as_deref().unwrap_or("(none)"),
            info.auth
        );
        found.insert(id);
    }
    if found != referred {
        return Err(format!("the Distribution refers to {referred:?}, the archive has {found:?}").into());
    }
    Ok(())
}

fn main() {
    let args: Vec<String> = env::args().collect();
    if args.len() != 3 {
        eprintln!("usage: kompou-pkg-reader <package.pkg> <out folder>");
        std::process::exit(2);
    }
    if let Err(e) = run(&args[1], Path::new(&args[2])) {
        eprintln!("{}: {e}", args[1]);
        std::process::exit(1);
    }
}
