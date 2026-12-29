//! tty [-s] (spec/full.md)

use std::ffi::CStr;
use std::os::raw::c_char;

use crate::shared::opts;
use crate::shared::stream;

extern "C" {
    fn isatty(fd: i32) -> i32;
    fn ttyname(fd: i32) -> *const c_char;
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"s")?;
    p.operands(0, 0)?;
    // SAFETY: isatty and ttyname only inspect fd 0; ttyname's result is a
    // NUL-terminated static buffer, copied before any other call.
    let name = unsafe {
        if isatty(0) == 1 {
            let name = ttyname(0);
            (!name.is_null()).then(|| CStr::from_ptr(name).to_bytes().to_vec())
        } else {
            None
        }
    };
    let silent = p.has(b's');
    match name {
        Some(name) => {
            if !silent {
                stream::out(&name);
                stream::out_byte(b'\n');
            }
            Ok(0)
        }
        None => {
            if !silent {
                stream::out(b"not a tty\n");
            }
            Ok(1)
        }
    }
}
