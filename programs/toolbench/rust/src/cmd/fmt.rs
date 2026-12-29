//! fmt [-w WIDTH] [FILE] (spec/standard.md): greedy paragraph filling.

use crate::shared::lines::{self, Lines};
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
    let p = opts::parse(args, b"w:")?;
    let width = usize::try_from(p.number(b'w', 75, numconv::parse_positive)?).unwrap_or(usize::MAX);
    let mut lines = Lines::open(p.single_input()?)?;
    // The output line being filled, and the current paragraph's indent.
    let mut cur: Option<Vec<u8>> = None;
    let mut indent = Vec::new();
    let flush = |cur: &mut Option<Vec<u8>>| {
        if let Some(line) = cur.take() {
            stream::out(&line);
            stream::out_byte(b'\n');
        }
    };
    while let Some(line) = lines.next_line()? {
        let content = lines::content(line);
        if content.iter().all(|&b| is_blank(b)) {
            flush(&mut cur);
            stream::out_byte(b'\n');
            continue;
        }
        if cur.is_none() {
            indent = content[..content.iter().take_while(|&&b| is_blank(b)).count()].to_vec();
        }
        for word in content.split(|&b| is_blank(b)).filter(|w| !w.is_empty()) {
            match &mut cur {
                Some(line) if line.len() + 1 + word.len() <= width => {
                    line.push(b' ');
                    line.extend_from_slice(word);
                }
                _ => {
                    flush(&mut cur);
                    cur = Some([&indent[..], word].concat());
                }
            }
        }
    }
    flush(&mut cur);
    Ok(0)
}
