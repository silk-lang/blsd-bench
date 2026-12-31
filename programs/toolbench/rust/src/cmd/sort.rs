//! sort [-rnu] [-k FIELD] [-t SEP] [FILE]... (spec/small.md)

use std::cmp::Ordering;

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
                match lines::find_byte(&content[i..], sep) {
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
        // A constant would have no real address, and processors compare nothing there very slowly.
        let mut frac = &key[int_end..int_end];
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

/// A line without its LF, and what it is sorted by.
struct Item<'a, K> {
    text: &'a [u8],
    key: K,
}

/// Sorts the lines of all inputs by their keys, then as a whole, and
/// prints them.
fn print_sorted<'a, K>(
    inputs: &'a [Vec<u8>],
    reverse: bool,
    unique: bool,
    key_of: impl Fn(&'a [u8]) -> K,
    key_cmp: impl Fn(&K, &K) -> Ordering,
) {
    let lines = inputs.iter().flat_map(|data| lines::split(data)).map(lines::content);
    let mut items: Vec<Item<K>> = lines.map(|text| Item { text, key: key_of(text) }).collect();
    // Equal items have the same text, so their order does not matter.
    items.sort_unstable_by(|a, b| key_cmp(&a.key, &b.key).then_with(|| a.text.cmp(b.text)));
    if reverse {
        items.reverse();
    }
    let mut prev: Option<&K> = None;
    for Item { text, key } in &items {
        if unique && prev.is_some_and(|p| key_cmp(p, key) == Ordering::Equal) {
            continue;
        }
        prev = Some(key);
        stream::out(text);
        stream::out_byte(b'\n');
    }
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
    // Every operand is read, so that each failure is reported.
    let inputs: Vec<_> = ops.iter().map(|op| stream::read_input(op)).collect();
    let Ok(inputs) = inputs.into_iter().collect::<Result<Vec<_>, _>>() else { return Ok(2) };
    let key_of = |text| if p.has(b'k') { &text[key_start(text, field, sep)..] } else { text };
    if numeric {
        print_sorted(&inputs, reverse, unique, |text| Number::parse(key_of(text)), Number::cmp);
    } else {
        print_sorted(&inputs, reverse, unique, key_of, |a, b| a.cmp(b));
    }
    Ok(0)
}
