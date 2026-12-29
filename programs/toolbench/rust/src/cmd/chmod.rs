//! chmod [-R] MODE PATH... (spec/full.md 2)

use std::fs::Metadata;

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn one(path: &[u8], m: &Metadata, mode: &fsx::Mode, status: &mut i32) {
    if let Err(e) = fsx::chmod(path, mode.apply(fsx::mode_bits(m), m.is_dir())) {
        diag::file_error(path, &e);
        *status = 2;
    }
}

fn below(path: &[u8], mode: &fsx::Mode, status: &mut i32) {
    let Some(names) = fsx::list_dir_or_report(path) else {
        *status = 2;
        return;
    };
    for n in names {
        let c = fsx::child(path, &n);
        let m = match fsx::lstat(&c) {
            Ok(m) => m,
            Err(e) => {
                diag::file_error(&c, &e);
                *status = 2;
                continue;
            }
        };
        if m.file_type().is_symlink() {
            continue;
        }
        one(&c, &m, mode, status);
        if m.is_dir() {
            below(&c, mode, status);
        }
    }
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"R")?;
    let ops = p.operands(2, usize::MAX)?;
    let mode = fsx::parse_mode(&ops[0])?;
    let mut status = 0;
    for path in &ops[1..] {
        let m = match fsx::stat(path) {
            Ok(m) => m,
            Err(e) => {
                diag::file_error(path, &e);
                status = 2;
                continue;
            }
        };
        one(path, &m, &mode, &mut status);
        if p.has(b'R') && m.is_dir() {
            below(path, &mode, &mut status);
        }
    }
    Ok(status)
}
