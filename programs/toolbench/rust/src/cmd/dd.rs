//! dd [OPERAND]... (spec/full.md 7)

use std::fs::File;
use std::io::{ErrorKind, Read, Seek, SeekFrom, Write};
use std::mem::ManuallyDrop;
use std::os::fd::FromRawFd;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, fsx, numconv, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// Standard input or output as a File that is never closed.
fn std_fd(fd: i32) -> ManuallyDrop<File> {
    // SAFETY: fds 0 and 1 stay open for the whole process; ManuallyDrop
    // keeps them from being closed.
    ManuallyDrop::new(unsafe { File::from_raw_fd(fd) })
}

fn read_retry(f: &mut File, buf: &mut [u8]) -> std::io::Result<usize> {
    loop {
        match f.read(buf) {
            Err(e) if e.kind() == ErrorKind::Interrupted => continue,
            r => return r,
        }
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let (mut iname, mut oname) = (None, None);
    let (mut bs, mut count, mut skip, mut seek) = (512u64, None, 0u64, 0u64);
    let (mut notrunc, mut ucase, mut lcase) = (false, false, false);
    for a in p.operands(0, usize::MAX)? {
        let Some(eq) = a.iter().position(|&b| b == b'=') else {
            return Err(opts::invalid_argument(a));
        };
        let (key, val) = (&a[..eq], &a[eq + 1..]);
        let count_of = |v: &[u8]| numconv::parse_count(v).ok_or_else(|| opts::invalid_number(v));
        match key {
            b"if" => iname = Some(val),
            b"of" => oname = Some(val),
            b"bs" => bs = numconv::parse_size(val).filter(|&v| v > 0).ok_or_else(|| opts::invalid_number(val))?,
            b"count" => count = Some(count_of(val)?),
            b"skip" => skip = count_of(val)?,
            b"seek" => seek = count_of(val)?,
            b"conv" => {
                let items: Vec<&[u8]> = val.split(|&b| b == b',').collect();
                if items.iter().any(|x| !matches!(*x, b"notrunc" | b"ucase" | b"lcase")) {
                    return Err(opts::invalid_argument(val));
                }
                (notrunc, ucase, lcase) = (items.contains(&&b"notrunc"[..]), items.contains(&&b"ucase"[..]), items.contains(&&b"lcase"[..]));
                if ucase && lcase {
                    return Err(diag::usage("conflicting options", b""));
                }
            }
            _ => return Err(opts::invalid_argument(a)),
        }
    }
    let ishown = iname.unwrap_or(b"-");
    let oshown = oname.unwrap_or(b"-");
    let mut input = match iname {
        Some(n) => ManuallyDrop::new(File::open(std::ffi::OsStr::from_bytes(n)).map_err(|e| stream::fail(n, &e))?),
        None => std_fd(0),
    };
    let mut output = match oname {
        Some(n) => ManuallyDrop::new(fsx::open_write(n, false, 0o666, 0).map_err(|e| stream::fail(n, &e))?),
        None => std_fd(1),
    };
    let off = u128::from(seek) * u128::from(bs);
    let positioned = i64::try_from(off).map_err(|_| fsx::errno(fsx::EIO)).and_then(|off| {
        if off != 0 {
            output.seek(SeekFrom::Current(off))?;
        }
        if oname.is_some() && !notrunc {
            output.set_len(off as u64)?;
        }
        Ok(())
    });
    positioned.map_err(|e| stream::fail(oshown, &e))?;
    let cap = usize::try_from(bs).unwrap_or(usize::MAX).min(1 << 26);
    let mut buf = vec![0u8; cap];
    let mut left = u128::from(skip) * u128::from(bs);
    while left > 0 {
        let want = usize::try_from(left.min(cap as u128)).expect("bounded");
        let n = read_retry(&mut input, &mut buf[..want]).map_err(|e| stream::fail(ishown, &e))?;
        if n == 0 {
            break;
        }
        left -= n as u128;
    }
    let (mut full, mut part, mut total) = (0u64, 0u64, 0u64);
    while count.is_none_or(|c| full + part < c) {
        let n = read_retry(&mut input, &mut buf).map_err(|e| stream::fail(ishown, &e))?;
        if n == 0 {
            break;
        }
        if n as u64 == bs {
            full += 1;
        } else {
            part += 1;
        }
        let block = &mut buf[..n];
        if ucase {
            block.make_ascii_uppercase();
        } else if lcase {
            block.make_ascii_lowercase();
        }
        output.write_all(block).map_err(|e| stream::fail(oshown, &e))?;
        total += n as u64;
    }
    if oname.is_some() {
        drop(ManuallyDrop::into_inner(output));
    }
    let report = format!("{full}+{part} records in\n{full}+{part} records out\n{total} bytes copied\n");
    let _ = std::io::stderr().write_all(report.as_bytes());
    Ok(0)
}
