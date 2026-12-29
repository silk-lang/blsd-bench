//! pathchk [-p] PATH... (spec/full.md): lexical path checks.

use crate::shared::diag;
use crate::shared::opts;

fn check(path: &[u8], portable: bool) -> Option<&'static str> {
    if path.is_empty() {
        return Some("empty file name");
    }
    let (max_path, max_component) = if portable { (255, 14) } else { (4095, 255) };
    if path.len() > max_path {
        return Some("name too long");
    }
    if path.split(|&b| b == b'/').any(|c| c.len() > max_component) {
        return Some("component too long");
    }
    if portable && !path.iter().all(|&b| b.is_ascii_alphanumeric() || b"._-/".contains(&b)) {
        return Some("nonportable character");
    }
    None
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"p")?;
    let mut status = 0;
    for path in p.operands(1, usize::MAX)? {
        if let Some(msg) = check(path, p.has(b'p')) {
            if path.is_empty() {
                diag::error(msg.as_bytes());
            } else {
                diag::error(&[&path[..], b": ", msg.as_bytes()].concat());
            }
            status = 1;
        }
    }
    Ok(status)
}
