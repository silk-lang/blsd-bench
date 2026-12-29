//! unlink FILE (spec/full.md 2)

use std::ffi::OsStr;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(1, 1)?;
    if let Err(e) = std::fs::remove_file(OsStr::from_bytes(&ops[0])) {
        diag::file_error(&ops[0], &e);
        return Err(2);
    }
    Ok(0)
}
