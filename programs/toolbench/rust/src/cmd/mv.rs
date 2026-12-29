//! mv SRC... DEST (spec/full.md 2)

use std::ffi::OsStr;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let mut status = 0;
    for (src, dst) in fsx::dest_pairs(p.operands(0, usize::MAX)?)? {
        let Err(e) = std::fs::rename(OsStr::from_bytes(&src), OsStr::from_bytes(&dst)) else { continue };
        if e.raw_os_error() != Some(fsx::EXDEV) {
            diag::file_error(&src, &e);
            status = 2;
            continue;
        }
        let mut failed = false;
        fsx::copy_entry(&src, &dst, true, true, &mut failed);
        if failed {
            status = 2;
            continue;
        }
        match fsx::lstat(&src) {
            Ok(m) if m.is_dir() => {
                if !fsx::remove_tree(&src, false) {
                    status = 2;
                }
            }
            _ => {
                if let Err(e) = std::fs::remove_file(OsStr::from_bytes(&src)) {
                    diag::file_error(&src, &e);
                    status = 2;
                }
            }
        }
    }
    Ok(status)
}
