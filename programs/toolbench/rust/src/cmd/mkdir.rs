//! mkdir [-p] [-m MODE] DIR... (spec/full.md 2)

use crate::shared::{diag, fsx, opts};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"pm:")?;
    let mode = p.value(b'm').map(fsx::parse_mode).transpose()?;
    let parents = p.has(b'p');
    let mut status = 0;
    'ops: for d in p.operands(1, usize::MAX)? {
        if parents {
            for i in 1..d.len() {
                if d[i] == b'/' && d[i - 1] != b'/' && d[i..].iter().any(|&b| b != b'/') {
                    match fsx::make_dir(&d[..i], 0o777) {
                        Err(e) if e.kind() != std::io::ErrorKind::AlreadyExists => {
                            diag::file_error(d, &e);
                            status = 2;
                            continue 'ops;
                        }
                        _ => {}
                    }
                }
            }
        }
        if let Err(e) = fsx::make_dir(d, 0o777) {
            if !(parents && e.kind() == std::io::ErrorKind::AlreadyExists && fsx::is_dir(d)) {
                diag::file_error(d, &e);
                status = 2;
            }
            continue;
        }
        if let Some(m) = &mode {
            if let Err(e) = fsx::chmod(d, m.apply(0o777, true)) {
                diag::file_error(d, &e);
                status = 2;
            }
        }
    }
    Ok(status)
}
