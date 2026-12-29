//! hexdump [-C] [FILE] (spec/standard.md)

use std::fmt::Write;

use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"C")?;
    let canonical = p.has(b'C');
    let op = p.single_input()?;
    let mut input = stream::open_input(op)?;
    let mut text = String::new();
    let mut render = |offset: u64, bytes: &[u8]| {
        text.clear();
        if canonical {
            let _ = write!(text, "{offset:08x}  ");
            let area = text.len();
            for (i, b) in bytes.iter().enumerate() {
                let _ = write!(text, "{b:02x} {}", if i == 7 { " " } else { "" });
            }
            let pad = 49 - (text.len() - area).min(49);
            text.extend(std::iter::repeat_n(' ', pad));
            text.push_str(" |");
            text.extend(bytes.iter().map(|&b| if (0x20..=0x7e).contains(&b) { b as char } else { '.' }));
            text.push('|');
        } else {
            let _ = write!(text, "{offset:07x}");
            for pair in bytes.chunks(2) {
                let _ = write!(text, " {:04x}", u16::from_le_bytes([pair[0], pair.get(1).copied().unwrap_or(0)]));
            }
        }
        text.push('\n');
        stream::out(text.as_bytes());
    };
    let mut dump = stream::Dump::default();
    stream::each_chunk(&mut input, op, |chunk| dump.feed(chunk, &mut render))?;
    let total = dump.finish(&mut render);
    let end = if canonical { format!("{total:08x}\n") } else { format!("{total:07x}\n") };
    stream::out(end.as_bytes());
    Ok(0)
}
