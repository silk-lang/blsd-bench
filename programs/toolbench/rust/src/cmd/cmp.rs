//! cmp [-s] FILE1 [FILE2] (spec/small.md)

use crate::shared::diag;
use crate::shared::opts;
use crate::shared::stream;

fn line_count(data: &[u8]) -> usize {
    1 + data.iter().filter(|&&b| b == b'\n').count()
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"s")?;
    let silent = p.has(b's');
    let ops = p.operands(1, 2)?;
    let (a_op, b_op): (&[u8], &[u8]) = (&ops[0], ops.get(1).map_or(b"-", |o| o));
    let a = stream::read_input(a_op)?;
    let b = stream::read_input(b_op)?;
    if let Some(i) = a.iter().zip(&b).position(|(x, y)| x != y) {
        if !silent {
            let msg = format!(" differ: char {}, line {}\n", i + 1, line_count(&a[..i]));
            stream::out(&[a_op, b" ", b_op, msg.as_bytes()].concat());
        }
        return Ok(1);
    }
    if a.len() == b.len() {
        return Ok(0);
    }
    let (name, short) = if a.len() < b.len() { (a_op, &a) } else { (b_op, &b) };
    if !silent {
        let msg = format!(" after byte {}, line {}", short.len(), line_count(short));
        diag::error(&[b"EOF on ", name, msg.as_bytes()].concat());
    }
    Ok(1)
}
