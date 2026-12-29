//! rm [-r] [-f] PATH... (spec/full.md 2)

use std::ffi::OsStr;
use std::io::ErrorKind;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"rf")?;
    let force = p.has(b'f');
    let ops = p.operands(usize::from(!force), usize::MAX)?;
    let mut status = 0;
    for op in ops {
        let last = fsx::last_component(op);
        if !op.is_empty() && (op.iter().all(|&b| b == b'/') || last == b"." || last == b"..") {
            let mut msg = op.clone();
            msg.extend_from_slice(b": refusing to remove");
            diag::error(&msg);
            status = 2;
            continue;
        }
        let m = match fsx::lstat(op) {
            Ok(m) => m,
            Err(e) => {
                if !(force && e.kind() == ErrorKind::NotFound) {
                    diag::file_error(op, &e);
                    status = 2;
                }
                continue;
            }
        };
        if m.is_dir() {
            if !p.has(b'r') {
                diag::file_error(op, &fsx::errno(fsx::EISDIR));
                status = 2;
            } else if !fsx::remove_tree(op, force) {
                status = 2;
            }
            continue;
        }
        if let Err(e) = std::fs::remove_file(OsStr::from_bytes(op)) {
            diag::file_error(op, &e);
            status = 2;
        }
    }
    Ok(status)
}
