//! cut -b LIST | -f LIST [-d SEP] [-s] [FILE] (spec/small.md)

use crate::shared::diag;
use crate::shared::lines::{self, Lines};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

/// Disjoint, increasing 1-based ranges (inclusive) from a LIST.
fn parse_list(list: &[u8]) -> Option<Vec<(u64, u64)>> {
    let num = |s: &[u8]| numconv::parse_positive(s);
    let mut ranges = Vec::new();
    for part in list.split(|&b| b == b',') {
        let range = match part.iter().position(|&b| b == b'-') {
            None => {
                let n = num(part)?;
                (n, n)
            }
            Some(d) => {
                let (a, b) = (&part[..d], &part[d + 1..]);
                if a.is_empty() && b.is_empty() {
                    return None;
                }
                let lo = if a.is_empty() { 1 } else { num(a)? };
                let hi = if b.is_empty() { u64::MAX } else { num(b)? };
                if lo > hi {
                    return None;
                }
                (lo, hi)
            }
        };
        ranges.push(range);
    }
    ranges.sort_unstable();
    let mut merged: Vec<(u64, u64)> = Vec::new();
    for (lo, hi) in ranges {
        match merged.last_mut() {
            Some(last) if lo <= last.1.saturating_add(1) => last.1 = last.1.max(hi),
            _ => merged.push((lo, hi)),
        }
    }
    Some(merged)
}

fn selected(ranges: &[(u64, u64)], i: u64) -> bool {
    ranges.iter().any(|&(lo, hi)| lo <= i && i <= hi)
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"sb:f:d:")?;
    let list = match (p.value(b'b'), p.value(b'f')) {
        (Some(_), Some(_)) => return Err(diag::usage("conflicting options", b"")),
        (None, None) => return Err(diag::usage("missing option", b"")),
        (Some(list), None) | (None, Some(list)) => list,
    };
    let bytes = p.has(b'b');
    let ranges = parse_list(list).ok_or_else(|| opts::invalid_argument(list))?;
    let sep = match p.value(b'd') {
        None => b'\t',
        Some(&[b]) => b,
        Some(v) => return Err(opts::invalid_argument(v)),
    };
    let only_delimited = p.has(b's');
    let mut lines = Lines::open(p.single_input()?)?;
    while let Some(line) = lines.next_line()? {
        let content = lines::content(line);
        if bytes {
            let len = content.len() as u64;
            for &(lo, hi) in ranges.iter().take_while(|r| r.0 <= len) {
                stream::out(&content[lo as usize - 1..hi.min(len) as usize]);
            }
        } else if !content.contains(&sep) {
            if only_delimited {
                continue;
            }
            stream::out(content);
        } else {
            let fields = content.split(|&b| b == sep).zip(1..).filter(|&(_, i)| selected(&ranges, i));
            for (k, (field, _)) in fields.enumerate() {
                if k > 0 {
                    stream::out_byte(sep);
                }
                stream::out(field);
            }
        }
        stream::out_byte(b'\n');
    }
    Ok(0)
}
