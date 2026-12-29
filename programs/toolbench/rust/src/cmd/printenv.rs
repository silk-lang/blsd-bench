//! printenv [NAME]... (spec/full.md)

use std::ffi::OsStr;
use std::os::unix::ffi::{OsStrExt, OsStringExt};

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let names = p.operands(0, usize::MAX)?;
    if names.is_empty() {
        for (name, value) in std::env::vars_os() {
            stream::out(&[name.into_vec(), b"=".to_vec(), value.into_vec(), b"\n".to_vec()].concat());
        }
        return Ok(0);
    }
    let mut status = 0;
    for name in names {
        let value = if name.is_empty() || name.contains(&b'=') { None } else { std::env::var_os(OsStr::from_bytes(name)) };
        match value {
            Some(value) => {
                stream::out(&value.into_vec());
                stream::out_byte(b'\n');
            }
            None => status = 1,
        }
    }
    Ok(status)
}
