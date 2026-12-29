//! rev [FILE] (spec/small.md): reverse the bytes of each line.

use crate::shared::lines::{self, Lines};
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let mut lines = Lines::open(p.single_input()?)?;
    let mut buf = Vec::new();
    while let Some(line) = lines.next_line()? {
        let content = lines::content(line);
        buf.clear();
        buf.extend(content.iter().rev());
        buf.extend_from_slice(&line[content.len()..]);
        stream::out(&buf);
    }
    Ok(0)
}
