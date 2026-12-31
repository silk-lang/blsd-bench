//! vis [-o] [FILE] (spec/full.md): make bytes visible.

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"o")?;
    let octal = p.has(b'o');
    let op = p.single_input()?;
    let mut input = stream::open_input(op)?;
    let mut out = Vec::new();
    stream::each_chunk(&mut input, op, |chunk| {
        out.clear();
        for &b in chunk {
            let c_style = match b {
                0x07 => Some(b'a'),
                0x08 => Some(b'b'),
                0x0c => Some(b'f'),
                0x0b => Some(b'v'),
                0x0d => Some(b'r'),
                _ => None,
            };
            match b {
                b'\\' => out.extend_from_slice(b"\\\\"),
                b'\t' | b'\n' | 0x20..=0x7e => out.push(b),
                _ => match c_style.filter(|_| !octal) {
                    Some(c) => out.extend_from_slice(&[b'\\', c]),
                    None => out.extend_from_slice(&[b'\\', b'0' + (b >> 6), b'0' + (b >> 3 & 7), b'0' + (b & 7)]),
                },
            }
        }
        stream::out(&out);
    })?;
    Ok(0)
}
