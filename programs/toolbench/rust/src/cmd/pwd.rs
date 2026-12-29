//! pwd (spec/full.md): the physical current directory.

use std::os::unix::ffi::OsStringExt;

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    p.operands(0, 0)?;
    let dir = std::env::current_dir().map_err(|e| stream::fail(b".", &e))?;
    stream::out(&dir.into_os_string().into_vec());
    stream::out_byte(b'\n');
    Ok(0)
}
