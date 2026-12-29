//! crc32 [FILE]... (spec/full.md): zlib CRC-32.

use crate::shared::digest::Crc32;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let dash = [b"-".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dash[..],
        ops => ops,
    };
    let mut status = 0;
    for op in ops {
        let mut crc = Crc32::default();
        let summed = stream::open_input(op).and_then(|mut input| stream::each_chunk(&mut input, op, |c| crc.update(c)));
        match summed {
            Ok(()) => stream::out(&[format!("{:08x}  ", crc.value()).as_bytes(), op, b"\n"].concat()),
            Err(s) => status = s,
        }
    }
    Ok(status)
}
