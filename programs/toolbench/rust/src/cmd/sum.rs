//! sum [-r | -s] [FILE]... (spec/full.md): BSD and System V checksums.

use crate::shared::diag;
use crate::shared::digest::{BsdSum, SysvSum};
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"rs")?;
    if p.has(b'r') && p.has(b's') {
        return Err(diag::usage("conflicting options", b""));
    }
    let sysv = p.has(b's');
    let named = p.operands(0, usize::MAX)?;
    let dash = [b"-".to_vec()];
    let mut status = 0;
    for op in if named.is_empty() { &dash[..] } else { named } {
        let (mut bsd, mut sv) = (BsdSum::default(), SysvSum::default());
        let summed = stream::open_input(op).and_then(|mut input| {
            stream::each_chunk(&mut input, op, |c| if sysv { sv.update(c) } else { bsd.update(c) })
        });
        if let Err(s) = summed {
            status = s;
            continue;
        }
        let mut line = if sysv {
            format!("{} {}", sv.value(), sv.size().div_ceil(512))
        } else {
            format!("{:05} {:5}", bsd.value(), bsd.size().div_ceil(1024))
        }
        .into_bytes();
        if !named.is_empty() {
            line.push(b' ');
            line.extend_from_slice(op);
        }
        line.push(b'\n');
        stream::out(&line);
    }
    Ok(status)
}
