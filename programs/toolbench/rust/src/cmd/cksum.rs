//! cksum [FILE]... (spec/small.md): POSIX CRC and byte count.

use crate::shared::digest::Cksum;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(0, usize::MAX)?;
    let dash = [b"-".to_vec()];
    let mut status = 0;
    for op in if ops.is_empty() { &dash[..] } else { ops } {
        let mut sum = Cksum::default();
        let summed = stream::open_input(op).and_then(|mut input| stream::each_chunk(&mut input, op, |c| sum.update(c)));
        if summed.is_err() {
            status = 2;
            continue;
        }
        stream::out_u64(u64::from(sum.crc()));
        stream::out_byte(b' ');
        stream::out_u64(sum.size());
        if !ops.is_empty() {
            stream::out_byte(b' ');
            stream::out(op);
        }
        stream::out_byte(b'\n');
    }
    Ok(status)
}
