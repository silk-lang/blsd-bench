//! link FILE1 FILE2 (spec/full.md 2)

use std::ffi::OsStr;
use std::io::ErrorKind;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(2, 2)?;
    if let Err(e) = std::fs::hard_link(OsStr::from_bytes(&ops[0]), OsStr::from_bytes(&ops[1])) {
        diag::file_error(if e.kind() == ErrorKind::AlreadyExists { &ops[1] } else { &ops[0] }, &e);
        return Err(2);
    }
    Ok(0)
}
