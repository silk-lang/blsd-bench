//! grep [-Fvcn] PATTERN [FILE] (spec/m1.md): literal substring search.

use crate::shared::lines::{self, Lines};
use crate::shared::opts;
use crate::shared::stream;

fn contains(hay: &[u8], needle: &[u8]) -> bool {
    let Some((&first, rest)) = needle.split_first() else { return true };
    if needle.len() > hay.len() {
        return false;
    }
    let last = hay.len() - needle.len();
    let mut i = 0;
    while let Some(p) = hay[i..=last].iter().position(|&b| b == first) {
        let at = i + p;
        if &hay[at + 1..at + needle.len()] == rest {
            return true;
        }
        i = at + 1;
        if i > last {
            break;
        }
    }
    false
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"Fvcn")?;
    let (invert, count, number) = (p.has(b'v'), p.has(b'c'), p.has(b'n'));
    let ops = p.operands(1, 2)?;
    let pattern = &ops[0];
    let mut lines = Lines::open(ops.get(1).map_or(b"-", |a| a))?;
    let (mut lineno, mut selected) = (0u64, 0u64);
    while let Some(line) = lines.next_line()? {
        let line = lines::content(line);
        lineno += 1;
        if contains(line, pattern) == invert {
            continue;
        }
        selected += 1;
        if count {
            continue;
        }
        if number {
            stream::out_u64(lineno);
            stream::out_byte(b':');
        }
        stream::out(line);
        stream::out_byte(b'\n');
    }
    if count {
        stream::out_u64(selected);
        stream::out_byte(b'\n');
    }
    Ok(if selected > 0 { 0 } else { 1 })
}
