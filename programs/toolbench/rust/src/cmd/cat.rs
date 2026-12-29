//! cat [FILE]... (spec/m1.md)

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
        let copied = stream::open_input(op).and_then(|mut input| stream::each_chunk(&mut input, op, stream::out));
        if copied.is_err() {
            status = 2;
        }
    }
    Ok(status)
}
