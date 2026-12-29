//! wc [-lwc] [FILE] (spec/m1.md)

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"lwc")?;
    let op = p.single_input()?;
    let mut want = [p.has(b'l'), p.has(b'w'), p.has(b'c')];
    if want == [false; 3] {
        want = [true; 3];
    }
    let mut input = stream::open_input(op)?;
    let (mut lines, mut words, mut bytes) = (0u64, 0u64, 0u64);
    let mut in_word = false;
    stream::each_chunk(&mut input, op, |chunk| {
        bytes += chunk.len() as u64;
        for &b in chunk {
            lines += u64::from(b == b'\n');
            let ws = matches!(b, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r');
            words += u64::from(!ws && !in_word);
            in_word = !ws;
        }
    })?;
    let counts = [lines, words, bytes];
    for (i, (&v, _)) in counts.iter().zip(want).filter(|&(_, w)| w).enumerate() {
        if i > 0 {
            stream::out_byte(b' ');
        }
        stream::out_u64(v);
    }
    if !p.operands(0, 1)?.is_empty() {
        stream::out_byte(b' ');
        stream::out(op);
    }
    stream::out_byte(b'\n');
    Ok(0)
}
