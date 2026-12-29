//! unexpand [-a] [-t N] [FILE] (spec/small.md): runs of blanks to tabs.

use crate::shared::lines::Lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn is_blank(b: u8) -> bool {
    b == b' ' || b == b'\t'
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"at:")?;
    let n = p.number(b't', 8, numconv::parse_positive)?;
    let every_run = p.has(b'a');
    let mut lines = Lines::open(p.single_input()?)?;
    while let Some(line) = lines.next_line()? {
        let (mut col, mut i) = (0u64, 0);
        while i < line.len() {
            if !is_blank(line[i]) || !(every_run || i == 0) {
                // Copy up to the next blank (or the rest without -a).
                let end = if every_run {
                    line[i..].iter().position(|&b| is_blank(b)).map_or(line.len(), |k| i + k)
                } else {
                    line.len()
                };
                stream::out(&line[i..end]);
                col += (end - i) as u64;
                i = end;
                continue;
            }
            let run_len = line[i..].iter().take_while(|&&b| is_blank(b)).count();
            let run = &line[i..i + run_len];
            let c0 = col;
            for &b in run {
                col = if b == b'\t' { col + (n - col % n) } else { col + 1 };
            }
            let stops = col / n - c0 / n;
            if run == b" " || stops == 0 {
                stream::out(run);
            } else {
                stream::out_repeat(b'\t', stops);
                stream::out_repeat(b' ', col - col / n * n);
            }
            i += run_len;
        }
    }
    Ok(0)
}
