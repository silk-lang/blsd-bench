//! comm [-123] FILE1 FILE2 (spec/standard.md): merge two sorted inputs
//! into three columns.

use std::cmp::Ordering;

use crate::shared::lines;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"123")?;
    let show = [!p.has(b'1'), !p.has(b'2'), !p.has(b'3')];
    let ops = p.operands(2, 2)?;
    let a = stream::read_input(&ops[0])?;
    let b = stream::read_input(&ops[1])?;
    let emit = |col: usize, line: &[u8]| {
        if show[col] {
            stream::out_repeat(b'\t', show[..col].iter().filter(|&&s| s).count() as u64);
            stream::out(line);
            stream::out_byte(b'\n');
        }
    };
    let xs: Vec<&[u8]> = lines::split(&a).map(lines::content).collect();
    let ys: Vec<&[u8]> = lines::split(&b).map(lines::content).collect();
    let (mut i, mut j) = (0, 0);
    while i < xs.len() && j < ys.len() {
        match xs[i].cmp(ys[j]) {
            Ordering::Less => {
                emit(0, xs[i]);
                i += 1;
            }
            Ordering::Greater => {
                emit(1, ys[j]);
                j += 1;
            }
            Ordering::Equal => {
                emit(2, xs[i]);
                (i, j) = (i + 1, j + 1);
            }
        }
    }
    xs[i..].iter().for_each(|x| emit(0, x));
    ys[j..].iter().for_each(|y| emit(1, y));
    Ok(0)
}
