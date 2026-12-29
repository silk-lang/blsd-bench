//! xxd [-p] [-r] [-c COLS] [FILE] (spec/full.md): hex dumps and back.

use crate::shared::codec;
use crate::shared::diag;
use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn is_space(b: u8) -> bool {
    matches!(b, b' ' | b'\t' | b'\n' | 0x0b | 0x0c | b'\r')
}

/// The hex digits of a dump line: between its first `: ` and the next two
/// consecutive spaces (or the line end), spaces removed.
fn dump_digits(content: &[u8]) -> &[u8] {
    let Some(colon) = content.windows(2).position(|w| w == b": ") else { return b"" };
    let rest = &content[colon + 2..];
    &rest[..rest.windows(2).position(|w| w == b"  ").unwrap_or(rest.len())]
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"prc:")?;
    let plain = p.has(b'p');
    let cols = p.number(b'c', if plain { 30 } else { 16 }, numconv::parse_positive)?;
    let cols = usize::try_from(cols).unwrap_or(usize::MAX);
    let op = p.single_input()?;
    let data = stream::read_input(op)?;
    if p.has(b'r') {
        let decoded = if plain {
            let digits: Vec<u8> = data.iter().copied().filter(|&b| !is_space(b)).collect();
            codec::hex_decode(&digits)
        } else {
            // Each line's digits must decode on their own.
            lines::split(&data)
                .map(|l| {
                    let digits: Vec<u8> = dump_digits(lines::content(l)).iter().copied().filter(|&b| b != b' ').collect();
                    codec::hex_decode(&digits)
                })
                .collect::<Option<Vec<_>>>()
                .map(|parts| parts.concat())
        };
        stream::out(&decoded.ok_or_else(|| diag::data_error(op))?);
        return Ok(0);
    }
    for (k, row) in data.chunks(cols).enumerate() {
        let hex = codec::hex_encode(row);
        if plain {
            stream::out(&hex);
            stream::out_byte(b'\n');
            continue;
        }
        let mut line = format!("{:08x}: ", k * cols).into_bytes();
        let area = line.len();
        for (i, pair) in hex.chunks(2).enumerate() {
            line.extend_from_slice(pair);
            if i % 2 == 1 {
                line.push(b' ');
            }
        }
        let width = 2 * cols + cols.div_ceil(2);
        line.resize(area + width.max(line.len() - area), b' ');
        line.push(b' ');
        line.extend(row.iter().map(|&b| if (0x20..=0x7e).contains(&b) { b } else { b'.' }));
        line.push(b'\n');
        stream::out(&line);
    }
    Ok(0)
}
