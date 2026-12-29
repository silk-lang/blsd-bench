//! head [-n COUNT] [FILE] (spec/m1.md)

use crate::shared::lines::Lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"n:")?;
    let count = p.number(b'n', 10, numconv::parse_count)?;
    let mut lines = Lines::open(p.single_input()?)?;
    for _ in 0..count {
        match lines.next_line()? {
            Some(line) => stream::out(line),
            None => break,
        }
    }
    Ok(0)
}
