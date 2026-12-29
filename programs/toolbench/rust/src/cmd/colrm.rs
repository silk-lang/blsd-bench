//! colrm [START [END]] (spec/full.md): remove byte columns from stdin.

use crate::shared::lines::{self, Lines};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(0, 2)?;
    let count = |s: &Vec<u8>| numconv::parse_count(s).ok_or_else(|| opts::invalid_number(s));
    let start = ops.first().map(count).transpose()?;
    if start == Some(0) {
        return Err(opts::invalid_argument(&ops[0]));
    }
    let end = ops.get(1).map(count).transpose()?;
    if let (Some(s), Some(e)) = (start, end) {
        if e == 0 || e < s {
            return Err(opts::invalid_argument(&ops[1]));
        }
    }
    let mut lines = Lines::open(b"-")?;
    while let Some(line) = lines.next_line()? {
        let Some(start) = start else {
            stream::out(line);
            continue;
        };
        let content = lines::content(line);
        let len = content.len() as u64;
        let from = (start - 1).min(len) as usize;
        let to = end.map_or(len, |e| e.min(len)) as usize;
        stream::out(&content[..from]);
        stream::out(&content[to.max(from)..]);
        stream::out(&line[content.len()..]);
    }
    Ok(0)
}
