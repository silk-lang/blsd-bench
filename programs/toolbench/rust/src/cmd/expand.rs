//! expand [-t N] [FILE] (spec/small.md): tabs to spaces.

use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"t:")?;
    let n = p.number(b't', 8, numconv::parse_positive)?;
    let op = p.single_input()?;
    let mut input = stream::open_input(op)?;
    let mut col = 0u64;
    stream::each_chunk(&mut input, op, |chunk| {
        // Copy runs without tabs whole; only columns need per-byte work.
        for piece in chunk.split_inclusive(|&b| b == b'\t') {
            let (text, tab) = match piece.split_last() {
                Some((b'\t', text)) => (text, true),
                _ => (piece, false),
            };
            stream::out(text);
            col = match text.iter().rposition(|&b| b == b'\n') {
                Some(i) => (text.len() - i - 1) as u64,
                None => col + text.len() as u64,
            };
            if tab {
                let k = n - col % n;
                stream::out_repeat(b' ', k);
                col += k;
            }
        }
    })?;
    Ok(0)
}
