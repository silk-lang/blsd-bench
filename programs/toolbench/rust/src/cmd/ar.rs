//! ar KEY ARCHIVE [FILE]... (spec/full.md 8)

use std::io::{ErrorKind, Write};

use crate::shared::archive::{self, AR_MAGIC};
use crate::shared::{diag, fsx, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn write_archive(archive: &[u8], members: &archive::Members) -> Result<(), i32> {
    let blob = archive::ar_serialize(members);
    fsx::open_write(archive, true, 0o666, 0).and_then(|mut f| f.write_all(&blob)).map_err(|e| stream::fail(archive, &e))
}

fn not_found(name: &[u8]) {
    diag::error(&[name, b": not found"].concat());
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(1, usize::MAX)?;
    let key = &ops[0];
    if key.is_empty() || !b"rdtxp".contains(&key[0]) || key[1..].iter().any(|c| !b"cv".contains(c)) {
        return Err(opts::invalid_argument(key));
    }
    let ops = p.operands(2, usize::MAX)?;
    let (op, verbose) = (key[0], key[1..].contains(&b'v'));
    let (archive, names) = (&ops[1], &ops[2..]);
    let data = match stream::open(archive).and_then(|mut i| stream::read_all(&mut i)) {
        Ok(d) => d,
        Err(e) if e.kind() == ErrorKind::NotFound && op == b'r' => AR_MAGIC.to_vec(),
        Err(e) => return Err(stream::fail(archive, &e)),
    };
    let mut members = archive::ar_parse(&data).map_err(|_| diag::data_error(archive))?;
    let mut failed = false;
    match op {
        b'r' => {
            for f in names {
                let mname = f.rsplit(|&b| b == b'/').next().unwrap_or(f);
                if mname.len() > 15 {
                    diag::error(&[&f[..], b": name too long"].concat());
                    failed = true;
                    continue;
                }
                let body = match stream::open(f).and_then(|mut i| stream::read_all(&mut i)) {
                    Ok(b) => b,
                    Err(e) => {
                        diag::file_error(f, &e);
                        failed = true;
                        continue;
                    }
                };
                match members.iter_mut().find(|m| m.0 == mname) {
                    Some(m) => m.1 = body,
                    None => members.push((mname.to_vec(), body)),
                }
                if verbose {
                    stream::out(&[b"a - ", mname, b"\n"].concat());
                }
            }
            write_archive(archive, &members)?;
        }
        b'd' => {
            for nm in names {
                match members.iter().position(|m| m.0 == *nm) {
                    Some(k) => {
                        members.remove(k);
                        if verbose {
                            stream::out(&[b"d - ", &nm[..], b"\n"].concat());
                        }
                    }
                    None => {
                        not_found(nm);
                        failed = true;
                    }
                }
            }
            write_archive(archive, &members)?;
        }
        _ => {
            let mut chosen: Vec<&(Vec<u8>, Vec<u8>)> = Vec::new();
            if names.is_empty() {
                chosen.extend(&members);
            }
            for nm in names {
                let before = chosen.len();
                chosen.extend(members.iter().filter(|m| m.0 == *nm));
                if chosen.len() == before {
                    not_found(nm);
                    failed = true;
                }
            }
            for (name, body) in chosen {
                match op {
                    b't' => {
                        if verbose {
                            stream::out(format!("rw-r--r-- 0/0 {} ", body.len()).as_bytes());
                        }
                        stream::out(name);
                        stream::out_byte(b'\n');
                    }
                    b'p' => stream::out(body),
                    _ => {
                        if let Err(e) = fsx::open_write(name, true, 0o666, 0).and_then(|mut f| f.write_all(body)) {
                            diag::file_error(name, &e);
                            failed = true;
                            continue;
                        }
                        if verbose {
                            stream::out(&[b"x - ", &name[..], b"\n"].concat());
                        }
                    }
                }
            }
        }
    }
    Ok(if failed { 2 } else { 0 })
}
