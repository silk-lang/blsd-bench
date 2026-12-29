//! stat [-L] [-c FORMAT] PATH... (spec/standard.md)

use std::os::unix::fs::MetadataExt;

use crate::shared::fsx;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"Lc:")?;
    let format = p.value(b'c').unwrap_or(b"%n %F %a %s");
    let follow = p.has(b'L');
    let mut status = 0;
    for op in p.operands(1, usize::MAX)? {
        let m = match if follow { fsx::stat(op) } else { fsx::lstat(op) } {
            Ok(m) => m,
            Err(e) => {
                status = stream::fail(op, &e);
                continue;
            }
        };
        let mut i = 0;
        while i < format.len() {
            let (c, d) = (format[i], format.get(i + 1).copied());
            let Some(d) = d.filter(|_| c == b'%') else {
                stream::out_byte(c);
                i += 1;
                continue;
            };
            match d {
                b'n' => stream::out(op),
                b'F' => stream::out(fsx::type_name(&m).as_bytes()),
                b's' => stream::out_u64(m.size()),
                b'a' => stream::out(format!("{:o}", m.mode() & 0o7777).as_bytes()),
                b'A' => stream::out(&fsx::mode_string(&m)),
                b'Y' => stream::out(fsx::mtime_secs(&m).to_string().as_bytes()),
                b'h' => stream::out_u64(m.nlink()),
                b'%' => stream::out_byte(b'%'),
                _ => stream::out(&[c, d]),
            }
            i += 2;
        }
        stream::out_byte(b'\n');
    }
    Ok(status)
}
