//! uniq [-cdu] [FILE] (spec/small.md): one line per group of adjacent
//! equal lines.

use crate::shared::lines::{self, Lines};
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"cdu")?;
    let (counts, dups, singles) = (p.has(b'c'), p.has(b'd'), p.has(b'u'));
    let mut lines = Lines::open(p.single_input()?)?;
    let emit = |content: &[u8], n: u64| {
        if (dups && n < 2) || (singles && n > 1) {
            return;
        }
        if counts {
            stream::out_u64_width(n, 7);
            stream::out_byte(b' ');
        }
        stream::out(content);
        stream::out_byte(b'\n');
    };
    let mut group: Option<(Vec<u8>, u64)> = None;
    while let Some(line) = lines.next_line()? {
        let content = lines::content(line);
        match &mut group {
            Some((prev, n)) if prev == content => *n += 1,
            Some((prev, n)) => {
                emit(prev, *n);
                prev.clear();
                prev.extend_from_slice(content);
                *n = 1;
            }
            None => group = Some((content.to_vec(), 1)),
        }
    }
    if let Some((prev, n)) = group {
        emit(&prev, n);
    }
    Ok(0)
}
