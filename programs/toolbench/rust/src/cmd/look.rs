//! look [-f] STRING FILE (spec/full.md): lines with a prefix.

use crate::shared::lines::{self, Lines};
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"f")?;
    let fold = p.has(b'f');
    let ops = p.operands(2, 2)?;
    let prefix = &ops[0];
    let mut lines = Lines::open(&ops[1])?;
    let mut found = false;
    while let Some(line) = lines.next_line()? {
        let line = lines::content(line);
        let hit = line.len() >= prefix.len()
            && if fold { line[..prefix.len()].eq_ignore_ascii_case(prefix) } else { line.starts_with(prefix) };
        if hit {
            found = true;
            stream::out(line);
            stream::out_byte(b'\n');
        }
    }
    Ok(if found { 0 } else { 1 })
}
