//! cpio -o|-i|-t [-d] [-v] (spec/full.md 8)

use std::io::Write;

use crate::shared::archive::{self, CpioReader, Kind};
use crate::shared::{diag, fsx, lines, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// A name on stderr without the diagnostic prefix.
fn err_raw(name: &[u8]) {
    let _ = std::io::stderr().write_all(&[name, b"\n"].concat());
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"oitdv")?;
    let modes: Vec<u8> = b"oit".iter().copied().filter(|&m| p.has(m)).collect();
    if modes.len() > 1 {
        return Err(diag::usage("conflicting options", b""));
    }
    let Some(&mode) = modes.first() else {
        return Err(diag::usage("missing option", b""));
    };
    p.operands(0, 0)?;
    let verbose = p.has(b'v');
    let mut failed = false;
    let data = stream::read_input(b"-")?;
    if mode == b'o' {
        let mut out = Vec::new();
        let mut ino = 0;
        for name in lines::split(&data).map(lines::content) {
            let entry = fsx::lstat(name).and_then(|m| {
                let body = match fsx::kind(&m) {
                    fsx::Kind::Regular => stream::open(name).and_then(|mut i| stream::read_all(&mut i))?,
                    fsx::Kind::Symlink => fsx::read_link(name)?,
                    _ => Vec::new(),
                };
                Ok((m, body))
            });
            let (m, body) = match entry {
                Ok(x) => x,
                Err(e) => {
                    diag::file_error(name, &e);
                    failed = true;
                    continue;
                }
            };
            ino += 1;
            let nlink = if m.is_dir() { 2 } else { 1 };
            use std::os::unix::fs::MetadataExt;
            let fields = [ino, i64::from(m.mode()), 0, 0, nlink, fsx::mtime_secs(&m), body.len() as i64, 0, 0, 0, 0];
            out.extend(archive::cpio_entry(fields, name, &body));
            if verbose {
                err_raw(name);
            }
        }
        out.extend(archive::cpio_entry([0, 0, 0, 0, 1, 0, 0, 0, 0, 0, 0], b"TRAILER!!!", b""));
        archive::pad_to(&mut out, 512);
        stream::out(&out);
        return Ok(if failed { 2 } else { 0 });
    }
    let mut dirs = archive::Dirs::new();
    let mut reader = CpioReader::new(&data);
    let result = loop {
        let e = match reader.next() {
            Ok(Some(e)) => e,
            Ok(None) => break Ok(()),
            Err(_) => break Err(()),
        };
        if mode == b't' {
            stream::out(e.name);
            stream::out_byte(b'\n');
            if verbose {
                err_raw(e.name);
            }
            continue;
        }
        let kind = match e.mode & 0o170000 {
            0o100000 => Kind::File,
            0o040000 => Kind::Dir,
            0o120000 => Kind::Link,
            _ => continue,
        };
        if archive::unsafe_name(e.name) {
            diag::error(&[e.name, b": unsafe path"].concat());
            failed = true;
            continue;
        }
        let member = archive::Extract {
            name: e.name,
            kind,
            mode: u64::from(e.mode),
            mtime: i64::from(e.mtime),
            data: e.body,
            link: e.body,
        };
        let made = archive::extract_member(&member, p.has(b'd'), &mut dirs);
        if let Err(err) = made {
            diag::file_error(e.name, &err);
            failed = true;
            continue;
        }
        if verbose {
            err_raw(e.name);
        }
    };
    archive::finish_dirs(&dirs);
    if result.is_err() {
        return Err(diag::data_error(b"-"));
    }
    Ok(if failed { 2 } else { 0 })
}
