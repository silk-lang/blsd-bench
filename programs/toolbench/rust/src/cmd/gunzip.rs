//! gzip [-c] [-d] [-k] [-f] [FILE]..., gunzip [-c] [-k] [-f] [FILE]...,
//! zcat [FILE]... (spec/full.md 8). This file is one of three identical
//! drivers; only `PROG` differs.

use std::fs::Metadata;
use std::io::{Read, Write};
use std::os::unix::ffi::OsStrExt;

use crate::shared::{deflate, diag, digest, fsx, opts, stream};

const PROG: &str = "gunzip";

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn decompress(data: &[u8]) -> Option<Vec<u8>> {
    let mut out = Vec::new();
    for m in deflate::gunzip_members(data).ok()? {
        if m.crc != digest::crc32(&m.data) || m.size != m.data.len() as u32 {
            return None;
        }
        out.extend_from_slice(&m.data);
    }
    Some(out)
}

/// The operand's contents and, for a named file, its status.
fn read(op: &[u8]) -> std::io::Result<(Option<Metadata>, Vec<u8>)> {
    if op == b"-" {
        let mut input = stream::open(op)?;
        return Ok((None, stream::read_all(&mut input)?));
    }
    let mut f = std::fs::File::open(std::ffi::OsStr::from_bytes(op))?;
    let m = f.metadata()?;
    let mut data = Vec::new();
    f.read_to_end(&mut data)?;
    Ok((Some(m), data))
}

fn write_target(target: &[u8], data: &[u8], m: &Metadata) -> std::io::Result<()> {
    let mut f = fsx::open_write(target, true, 0o600, 0)?;
    f.write_all(data)?;
    use std::os::unix::fs::PermissionsExt;
    f.set_permissions(std::fs::Permissions::from_mode(fsx::mode_bits(m)))?;
    drop(f);
    fsx::set_times(target, Some(fsx::mtime(m)))
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(
        args,
        match PROG {
            "gzip" => &b"cdkf"[..],
            "gunzip" => &b"ckf"[..],
            _ => &b""[..],
        },
    )?;
    let unpack = PROG != "gzip" || p.has(b'd');
    let to_stdout = PROG == "zcat" || p.has(b'c');
    let dash = [b"-".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dash[..],
        ops => ops,
    };
    let mut failed = false;
    for op in ops {
        let op = &op[..];
        if op != b"-" && unpack && !to_stdout && !op.ends_with(b".gz") {
            diag::error(&[op, b": unknown suffix"].concat());
            failed = true;
            continue;
        }
        let (meta, data) = match read(op) {
            Ok(x) => x,
            Err(e) => {
                diag::file_error(op, &e);
                failed = true;
                continue;
            }
        };
        let result = if unpack {
            match decompress(&data) {
                Some(r) => r,
                None => {
                    diag::data_error(op);
                    failed = true;
                    continue;
                }
            }
        } else {
            deflate::gzip_member(&data, digest::crc32(&data))
        };
        let Some(meta) = meta.filter(|_| !to_stdout) else {
            stream::out(&result);
            continue;
        };
        let target = if unpack { op[..op.len() - 3].to_vec() } else { [op, b".gz"].concat() };
        if fsx::lstat(&target).is_ok() && !p.has(b'f') {
            diag::error(&[&target[..], b": File exists"].concat());
            failed = true;
            continue;
        }
        if let Err(e) = write_target(&target, &result, &meta) {
            diag::file_error(&target, &e);
            failed = true;
            continue;
        }
        if !p.has(b'k') {
            if let Err(e) = std::fs::remove_file(std::ffi::OsStr::from_bytes(op)) {
                diag::file_error(op, &e);
                failed = true;
            }
        }
    }
    Ok(if failed { 2 } else { 0 })
}
