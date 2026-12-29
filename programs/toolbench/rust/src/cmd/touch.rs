//! touch [-c] [-d @EPOCH] FILE... (spec/full.md 2)

use std::io::ErrorKind;

use crate::shared::{diag, fsx, numconv, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"cd:")?;
    let times = match p.value(b'd') {
        None => None,
        Some(a) => match a.strip_prefix(b"@").and_then(numconv::parse_int) {
            Some(t) => Some((t, 0)),
            None => return Err(opts::invalid_number(a)),
        },
    };
    let mut status = 0;
    for f in p.operands(1, usize::MAX)? {
        let r = match fsx::set_times(f, times) {
            Err(e) if e.kind() == ErrorKind::NotFound => {
                if p.has(b'c') {
                    continue;
                }
                fsx::open_write(f, false, 0o666, fsx::O_NONBLOCK).and_then(|_| fsx::set_times(f, times))
            }
            r => r,
        };
        if let Err(e) = r {
            diag::file_error(f, &e);
            status = 2;
        }
    }
    Ok(status)
}
