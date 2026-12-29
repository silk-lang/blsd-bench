//! strings [-n MIN] [FILE] (spec/standard.md): runs of printable bytes.

use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn printable(b: u8) -> bool {
    (0x20..=0x7e).contains(&b) || b == b'\t'
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"n:")?;
    let least = usize::try_from(p.number(b'n', 4, numconv::parse_positive)?).unwrap_or(usize::MAX);
    let op = p.single_input()?;
    let mut input = stream::open_input(op)?;
    let mut run = Vec::new();
    let end_run = |run: &mut Vec<u8>| {
        if run.len() >= least {
            stream::out(run);
            stream::out_byte(b'\n');
        }
        run.clear();
    };
    stream::each_chunk(&mut input, op, |chunk| {
        for &b in chunk {
            if printable(b) {
                run.push(b);
            } else {
                end_run(&mut run);
            }
        }
    })?;
    end_run(&mut run);
    Ok(0)
}
