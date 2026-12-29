//! truncate -s SIZE FILE... (spec/full.md 2)

use crate::shared::{diag, fsx, numconv, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"s:")?;
    let Some(arg) = p.value(b's') else {
        return Err(diag::usage("missing option", b""));
    };
    let sign = arg.first().copied().filter(|c| *c == b'+' || *c == b'-');
    let size = numconv::parse_size(&arg[usize::from(sign.is_some())..]).ok_or_else(|| opts::invalid_number(arg))?;
    let mut status = 0;
    for f in p.operands(1, usize::MAX)? {
        let file = match fsx::open_write(f, false, 0o666, fsx::O_NONBLOCK) {
            Ok(file) => file,
            Err(e) => {
                diag::file_error(f, &e);
                status = 2;
                continue;
            }
        };
        let r = file.metadata().and_then(|m| {
            let cur = m.len();
            let new = match sign {
                Some(b'+') => cur.checked_add(size).filter(|&v| v < 1 << 63),
                Some(_) => Some(cur.saturating_sub(size)),
                None => Some(size),
            };
            match new {
                Some(n) => file.set_len(n),
                None => Err(fsx::errno(fsx::EIO)),
            }
        });
        if let Err(e) = r {
            diag::file_error(f, &e);
            status = 2;
        }
    }
    Ok(status)
}
