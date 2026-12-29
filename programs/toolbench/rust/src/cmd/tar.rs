//! tar -c|-t|-x [-v] [-f ARCHIVE] [-C DIR] [PATH]... (spec/full.md 8)

use std::ffi::OsStr;
use std::io::Write;
use std::os::unix::ffi::OsStrExt;

use crate::shared::archive::{self, Kind, TarReader};
use crate::shared::{diag, fsx, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// A name on stderr without the diagnostic prefix.
fn err_raw(name: &[u8]) {
    let _ = std::io::stderr().write_all(&[name, b"\n"].concat());
}

fn enter_dir(dir: Option<&[u8]>) -> Result<(), i32> {
    if let Some(d) = dir {
        std::env::set_current_dir(OsStr::from_bytes(d)).map_err(|e| stream::fail(d, &e))?;
    }
    Ok(())
}

fn trim_slashes(p: &[u8]) -> &[u8] {
    &p[..p.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1)]
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ctxvf:C:")?;
    let modes: Vec<u8> = b"ctx".iter().copied().filter(|&m| p.has(m)).collect();
    if modes.len() > 1 {
        return Err(diag::usage("conflicting options", b""));
    }
    let Some(&mode) = modes.first() else {
        return Err(diag::usage("missing option", b""));
    };
    let archive = p.value(b'f').unwrap_or(b"-");
    let verbose = p.has(b'v');
    let ops = p.operands(0, usize::MAX)?;
    if mode == b'c' {
        if ops.is_empty() {
            return Err(diag::usage("missing operand", b""));
        }
        return create(archive, p.value(b'C'), ops, verbose);
    }
    let data = stream::read_input(archive)?;
    enter_dir(p.value(b'C'))?;
    let paths: Vec<&[u8]> = ops.iter().map(|o| trim_slashes(o)).collect();
    let mut matched = vec![false; ops.len()];
    let mut failed = false;
    let mut dirs = archive::Dirs::new();
    let mut reader = TarReader::new(&data);
    let result = loop {
        let m = match reader.next() {
            Ok(Some(m)) => m,
            Ok(None) => break Ok(()),
            Err(_) => break Err(()),
        };
        let kind = match m.typeflag {
            b'0' | 0 => Kind::File,
            b'5' => Kind::Dir,
            b'2' => Kind::Link,
            _ => continue,
        };
        if !ops.is_empty() {
            let n = trim_slashes(&m.name);
            let mut hit = false;
            for (k, path) in paths.iter().enumerate() {
                if n == *path || (n.starts_with(path) && n.get(path.len()) == Some(&b'/')) {
                    matched[k] = true;
                    hit = true;
                }
            }
            if !hit {
                continue;
            }
        }
        if mode == b't' {
            if verbose {
                let bits = match kind {
                    Kind::File => 0o100000,
                    Kind::Dir => 0o040000,
                    Kind::Link => 0o120000,
                } | (m.mode as u32 & 0o777);
                let mut line = fsx::mode_string_bits(bits).to_vec();
                line.extend_from_slice(format!(" {} ", m.size).as_bytes());
                line.extend_from_slice(&m.name);
                if kind == Kind::Link {
                    line.extend_from_slice(b" -> ");
                    line.extend_from_slice(m.link);
                }
                line.push(b'\n');
                stream::out(&line);
            } else {
                stream::out(&m.name);
                stream::out_byte(b'\n');
            }
            continue;
        }
        if archive::unsafe_name(&m.name) {
            diag::error(&[&m.name[..], b": unsafe path"].concat());
            failed = true;
            continue;
        }
        if let Err(e) = archive::extract_member(
            &archive::Extract { name: &m.name, kind, mode: m.mode, mtime: m.mtime as i64, data: m.body, link: m.link },
            true,
            &mut dirs,
        ) {
            diag::file_error(&m.name, &e);
            failed = true;
            continue;
        }
        if verbose {
            err_raw(&m.name);
        }
    };
    archive::finish_dirs(&dirs);
    if result.is_err() {
        return Err(diag::data_error(archive));
    }
    for (k, op) in ops.iter().enumerate() {
        if !matched[k] {
            diag::error(&[&op[..], b": not found"].concat());
            failed = true;
        }
    }
    Ok(if failed { 2 } else { 0 })
}

struct Creator {
    out: Vec<u8>,
    verbose: bool,
    failed: bool,
}

impl Creator {
    fn add(&mut self, path: &[u8]) {
        let m = match fsx::lstat(path) {
            Ok(m) => m,
            Err(e) => return self.fail(path, &e),
        };
        let (kind, name, body, link) = match fsx::kind(&m) {
            fsx::Kind::Directory => {
                let name = if path.ends_with(b"/") { path.to_vec() } else { [path, b"/"].concat() };
                (Kind::Dir, name, Vec::new(), Vec::new())
            }
            fsx::Kind::Symlink => match fsx::read_link(path) {
                Ok(t) => (Kind::Link, path.to_vec(), Vec::new(), t),
                Err(e) => return self.fail(path, &e),
            },
            fsx::Kind::Regular => match stream::open(path).and_then(|mut i| stream::read_all(&mut i)) {
                Ok(body) => (Kind::File, path.to_vec(), body, Vec::new()),
                Err(e) => return self.fail(path, &e),
            },
            _ => return self.fail(path, &fsx::errno(fsx::EIO)),
        };
        match archive::tar_header(&name, fsx::mode_bits(&m), body.len() as u64, fsx::mtime_secs(&m), kind, &link) {
            None => {
                diag::error(&[path, b": name too long"].concat());
                self.failed = true;
            }
            Some(h) => {
                self.out.extend_from_slice(&h);
                self.out.extend_from_slice(&body);
                archive::pad_to(&mut self.out, 512);
                if self.verbose {
                    err_raw(&name);
                }
            }
        }
        if kind == Kind::Dir {
            let Some(names) = fsx::list_dir_or_report(path) else {
                self.failed = true;
                return;
            };
            for n in names {
                self.add(&fsx::child(path, &n));
            }
        }
    }

    fn fail(&mut self, path: &[u8], e: &std::io::Error) {
        diag::file_error(path, e);
        self.failed = true;
    }
}

fn create(archive: &[u8], dir: Option<&[u8]>, ops: &[Vec<u8>], verbose: bool) -> Result<i32, i32> {
    let mut file = None;
    if archive != b"-" {
        file = Some(fsx::open_write(archive, true, 0o666, 0).map_err(|e| stream::fail(archive, &e))?);
    }
    enter_dir(dir)?;
    let mut c = Creator { out: Vec::new(), verbose, failed: false };
    for op in ops {
        c.add(op);
    }
    c.out.extend_from_slice(&[0u8; 1024]);
    archive::pad_to(&mut c.out, 10240);
    match file {
        None => stream::out(&c.out),
        Some(mut f) => f.write_all(&c.out).map_err(|e| stream::fail(archive, &e))?,
    }
    Ok(if c.failed { 2 } else { 0 })
}
