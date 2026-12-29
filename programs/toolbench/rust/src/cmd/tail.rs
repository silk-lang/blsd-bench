//! tail [-n COUNT] [FILE] (spec/m1.md): a ring of the last COUNT lines.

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
    if count == 0 {
        return Ok(0);
    }
    // The ring grows up to COUNT slots (so memory follows the input, not
    // COUNT) and then reuses the oldest slot's allocation.
    let mut ring: Vec<Vec<u8>> = Vec::new();
    let mut next = 0;
    while let Some(line) = lines.next_line()? {
        if (ring.len() as u64) < count {
            ring.push(line.to_vec());
        } else {
            let slot = &mut ring[next];
            slot.clear();
            slot.extend_from_slice(line);
            next = (next + 1) % ring.len();
        }
    }
    // Once the ring is full, the oldest line is at `next`.
    let (newer, older) = ring.split_at(next);
    for line in older.iter().chain(newer) {
        stream::out(line);
    }
    Ok(0)
}
