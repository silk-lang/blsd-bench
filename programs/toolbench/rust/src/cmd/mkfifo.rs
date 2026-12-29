//! mkfifo [-m MODE] NAME... (spec/full.md 2)

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"m:")?;
    let mode = p.value(b'm').map(fsx::parse_mode).transpose()?;
    let mut status = 0;
    for n in p.operands(1, usize::MAX)? {
        if let Err(e) = fsx::make_fifo(n, 0o666) {
            diag::file_error(n, &e);
            status = 2;
            continue;
        }
        if let Some(m) = &mode {
            if let Err(e) = fsx::chmod(n, m.apply(0o666, false)) {
                diag::file_error(n, &e);
                status = 2;
            }
        }
    }
    Ok(status)
}
