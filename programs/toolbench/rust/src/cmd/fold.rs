//! fold [-s] [-w WIDTH] [FILE] (spec/small.md)

use crate::shared::lines::{self, Lines};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"sw:")?;
    let width = usize::try_from(p.number(b'w', 80, numconv::parse_positive)?).unwrap_or(usize::MAX);
    let at_spaces = p.has(b's');
    let mut lines = Lines::open(p.single_input()?)?;
    while let Some(line) = lines.next_line()? {
        let mut rest = lines::content(line);
        let term = &line[rest.len()..];
        while rest.len() > width {
            let space = if at_spaces { rest[..width].iter().rposition(|&b| b == b' ') } else { None };
            let (piece, tail) = rest.split_at(space.map_or(width, |i| i + 1));
            stream::out(piece);
            stream::out_byte(b'\n');
            rest = tail;
        }
        stream::out(rest);
        stream::out(term);
    }
    Ok(0)
}
