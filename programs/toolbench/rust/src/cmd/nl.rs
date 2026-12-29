//! nl [-b STYLE] [-w WIDTH] [-s SEP] [FILE] (spec/small.md)

use crate::shared::lines::{self, Lines};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"b:w:s:")?;
    let all = match p.value(b'b') {
        None | Some(b"t") => false,
        Some(b"a") => true,
        Some(v) => return Err(opts::invalid_argument(v)),
    };
    let width = p.number(b'w', 6, numconv::parse_positive)?;
    let sep = p.value(b's').unwrap_or(b"\t");
    let mut lines = Lines::open(p.single_input()?)?;
    let mut n = 0;
    while let Some(line) = lines.next_line()? {
        if all || !lines::content(line).is_empty() {
            n += 1;
            stream::out_u64_width(n, width);
            stream::out(sep);
        } else {
            stream::out_repeat(b' ', width + sep.len() as u64);
        }
        stream::out(line);
    }
    Ok(0)
}
