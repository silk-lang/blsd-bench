//! ln [-s] [-f] TARGET... [DEST] (spec/full.md 2)

use std::ffi::OsStr;
use std::io::ErrorKind;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"sf")?;
    let ops = p.operands(1, usize::MAX)?;
    let pairs = if ops.len() == 1 {
        vec![(ops[0].clone(), fsx::last_component(&ops[0]).to_vec())]
    } else {
        fsx::dest_pairs(ops)?
    };
    let symbolic = p.has(b's');
    let mut status = 0;
    for (t, d) in pairs {
        if p.has(b'f') {
            if let Ok(m) = fsx::lstat(&d) {
                if m.is_dir() {
                    diag::file_error(&d, &fsx::errno(fsx::EISDIR));
                    status = 2;
                    continue;
                }
                if let Err(e) = std::fs::remove_file(OsStr::from_bytes(&d)) {
                    diag::file_error(&d, &e);
                    status = 2;
                    continue;
                }
            }
        }
        let (tp, dp) = (OsStr::from_bytes(&t), OsStr::from_bytes(&d));
        let made = if symbolic { std::os::unix::fs::symlink(tp, dp) } else { std::fs::hard_link(tp, dp) };
        if let Err(e) = made {
            let who = if symbolic || e.kind() == ErrorKind::AlreadyExists { &d } else { &t };
            diag::file_error(who, &e);
            status = 2;
        }
    }
    Ok(status)
}
