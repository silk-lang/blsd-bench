//! tee [-a] [FILE]... (spec/small.md): copy standard input to standard
//! output and files.

use std::ffi::OsStr;
use std::fs::{File, OpenOptions};
use std::io::Write;
use std::os::unix::ffi::OsStrExt;

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"a")?;
    let append = p.has(b'a');
    let mut status = 0;
    // Files are created with mode 0666 & ~umask (OpenOptions' default).
    let mut files: Vec<(&[u8], Option<File>)> = Vec::new();
    for op in p.operands(0, usize::MAX)? {
        let opened = OpenOptions::new().write(true).create(true).append(append).truncate(!append).open(OsStr::from_bytes(op));
        match opened {
            Ok(f) => files.push((op, Some(f))),
            Err(e) => status = stream::fail(op, &e),
        }
    }
    let mut input = stream::open_input(b"-")?;
    stream::each_chunk(&mut input, b"-", |chunk| {
        stream::out(chunk);
        for (op, file) in &mut files {
            if let Some(Err(e)) = file.as_mut().map(|f| f.write_all(chunk)) {
                status = stream::fail(op, &e);
                *file = None;
            }
        }
    })?;
    Ok(status)
}
