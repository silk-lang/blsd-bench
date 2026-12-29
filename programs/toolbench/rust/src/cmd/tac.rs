//! tac [FILE] (spec/standard.md): lines in reverse order.

use crate::shared::lines;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let data = stream::read_input(p.single_input()?)?;
    let lines: Vec<&[u8]> = lines::split(&data).collect();
    lines.iter().rev().for_each(|line| stream::out(line));
    Ok(0)
}
