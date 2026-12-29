//! sort [-rnu] [-k FIELD] [-t SEP] [FILE]... (spec/small.md)

use std::cmp::Ordering;
use std::ops::Range;

use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn is_blank(b: u8) -> bool {
    b == b' ' || b == b'\t'
}

/// Offset of the key in content: the start of field `field` (1-based), or
/// the content's length when the line has fewer fields.
fn key_start(content: &[u8], field: u64, sep: Option<u8>) -> usize {
    let n = content.len();
    let mut i = 0;
    match sep {
        Some(sep) => {
            for _ in 1..field {
                match content[i..].iter().position(|&b| b == sep) {
                    Some(p) => i += p + 1,
                    None => return n,
                }
            }
            i
        }
        None => {
            let mut k = 0;
            loop {
                while i < n && is_blank(content[i]) {
                    i += 1;
                }
                if i >= n {
                    return n;
                }
                k += 1;
                if k == field {
                    return i;
                }
                while i < n && !is_blank(content[i]) {
                    i += 1;
                }
            }
        }
    }
}

/// The exact decimal value of a numeric key, as sign and digit strings
/// without insignificant zeros, so that comparison needs no rounding.
struct Number<'a> {
    neg: bool,
    int: &'a [u8],
    frac: &'a [u8],
}

impl<'a> Number<'a> {
    fn parse(key: &'a [u8]) -> Self {
        let digits = |s: &[u8]| s.iter().take_while(|b| b.is_ascii_digit()).count();
        let mut i = key.iter().take_while(|&&b| is_blank(b)).count();
        let neg = key.get(i) == Some(&b'-');
        i += usize::from(neg);
        let int_end = i + digits(&key[i..]);
        let mut frac: &[u8] = b"";
        if key.get(int_end) == Some(&b'.') {
            let s = int_end + 1;
            frac = &key[s..s + digits(&key[s..])];
        }
        let mut int = &key[i..int_end];
        while let [b'0', rest @ ..] = int {
            int = rest;
        }
        while let [rest @ .., b'0'] = frac {
            frac = rest;
        }
        let neg = neg && !(int.is_empty() && frac.is_empty());
        Number { neg, int, frac }
    }

    fn cmp(&self, other: &Self) -> Ordering {
        let magnitude = || self.int.len().cmp(&other.int.len()).then(self.int.cmp(other.int)).then(self.frac.cmp(other.frac));
        match (self.neg, other.neg) {
            (false, true) => Ordering::Greater,
            (true, false) => Ordering::Less,
            (false, false) => magnitude(),
            (true, true) => magnitude().reverse(),
        }
    }
}

struct Line<'a> {
    content: &'a [u8],
    key: &'a [u8],
    num: Option<Number<'a>>,
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"rnuk:t:")?;
    let field = p.number(b'k', 1, numconv::parse_positive)?;
    let sep = match p.value(b't') {
        Some(&[b]) => Some(b),
        Some(v) => return Err(opts::invalid_argument(v)),
        None => None,
    };
    let (numeric, reverse, unique) = (p.has(b'n'), p.has(b'r'), p.has(b'u'));
    let dash = [b"-".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dash[..],
        ops => ops,
    };
    // Every operand's lines, as ranges into one buffer.
    let mut data = Vec::new();
    let mut ranges: Vec<Range<usize>> = Vec::new();
    let mut failed = false;
    for op in ops {
        let Ok(bytes) = stream::read_input(op) else {
            failed = true;
            continue;
        };
        let mut at = data.len();
        data.extend_from_slice(&bytes);
        for line in lines::split(&bytes) {
            ranges.push(at..at + lines::content(line).len());
            at += line.len();
        }
    }
    if failed {
        return Ok(2);
    }
    let mut items: Vec<Line> = ranges
        .into_iter()
        .map(|r| {
            let content = &data[r];
            let key = if p.has(b'k') { &content[key_start(content, field, sep)..] } else { content };
            Line { content, key, num: numeric.then(|| Number::parse(key)) }
        })
        .collect();
    let key_cmp = |a: &Line, b: &Line| match (&a.num, &b.num) {
        (Some(x), Some(y)) => x.cmp(y),
        _ => a.key.cmp(b.key),
    };
    // Stable, so lines equal in key and content keep input order, also with -r.
    items.sort_by(|a, b| {
        let o = key_cmp(a, b).then_with(|| a.content.cmp(b.content));
        if reverse { o.reverse() } else { o }
    });
    let mut prev: Option<&Line> = None;
    for item in &items {
        if unique && prev.is_some_and(|q| key_cmp(q, item) == Ordering::Equal) {
            continue;
        }
        prev = Some(item);
        stream::out(item.content);
        stream::out_byte(b'\n');
    }
    Ok(0)
}
