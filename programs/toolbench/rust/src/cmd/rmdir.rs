//! rmdir [-p] DIR... (spec/full.md 2)

use std::ffi::OsStr;
use std::os::unix::ffi::OsStrExt;

use crate::shared::{diag, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn strip_slashes(p: &[u8]) -> &[u8] {
    let end = p.iter().rposition(|&b| b != b'/').map_or(0, |i| i + 1);
    &p[..end]
}

fn remove(p: &[u8]) -> bool {
    match std::fs::remove_dir(OsStr::from_bytes(p)) {
        Ok(()) => true,
        Err(e) => {
            diag::file_error(p, &e);
            false
        }
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"p")?;
    let mut status = 0;
    for d in p.operands(1, usize::MAX)? {
        if !p.has(b'p') {
            if !remove(d) {
                status = 2;
            }
            continue;
        }
        let mut path = strip_slashes(d);
        if path.is_empty() {
            path = d;
        }
        loop {
            if !remove(path) {
                status = 2;
                break;
            }
            let Some(i) = path.iter().rposition(|&b| b == b'/') else { break };
            path = strip_slashes(&path[..i]);
            if path.is_empty() {
                break;
            }
        }
    }
    Ok(status)
}
