//! tr [-ds] SET1 [SET2] (spec/small.md): translate, delete or squeeze
//! bytes of standard input.

use crate::shared::opts;
use crate::shared::stream;

/// One element of a SET before range expansion.
#[derive(Clone, Copy)]
struct Atom {
    byte: u8,
    /// An unescaped `-`, which can join a range.
    dash: bool,
}

fn atoms(set: &[u8]) -> Vec<Atom> {
    let mut out = Vec::new();
    let mut i = 0;
    while i < set.len() {
        let c = set[i];
        let esc = set.get(i + 1).copied().filter(|_| c == b'\\');
        let (byte, len) = match esc {
            Some(b'\\') => (b'\\', 2),
            Some(b'n') => (b'\n', 2),
            Some(b't') => (b'\t', 2),
            Some(b'0'..=b'7') => {
                // 1 to 3 octal digits; a value over 0o377 uses only two.
                let digits = set[i + 1..].iter().take(3).take_while(|b| matches!(b, b'0'..=b'7')).count();
                let value = |n: usize| set[i + 1..i + 1 + n].iter().fold(0u32, |v, &d| v * 8 + u32::from(d - b'0'));
                let n = if value(digits) > 0o377 { digits - 1 } else { digits };
                (value(n) as u8, 1 + n)
            }
            _ => (c, 1),
        };
        out.push(Atom { byte, dash: len == 1 && c == b'-' });
        i += len;
    }
    out
}

/// The bytes of a SET with ranges expanded.
fn parse_set(set: &[u8]) -> Result<Vec<u8>, i32> {
    let atoms = atoms(set);
    let mut out = Vec::new();
    let mut k = 0;
    while k < atoms.len() {
        if k + 2 < atoms.len() && atoms[k + 1].dash {
            let (lo, hi) = (atoms[k].byte, atoms[k + 2].byte);
            if hi < lo {
                return Err(opts::invalid_argument(set));
            }
            out.extend(lo..=hi);
            k += 3;
        } else {
            out.push(atoms[k].byte);
            k += 1;
        }
    }
    Ok(out)
}

fn member_table(bytes: &[u8]) -> [bool; 256] {
    let mut t = [false; 256];
    for &b in bytes {
        t[usize::from(b)] = true;
    }
    t
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ds")?;
    let (delete, squeeze) = (p.has(b'd'), p.has(b's'));
    p.operands(1, usize::MAX)?;
    let needs_set2 = delete == squeeze;
    let ops = p.operands(if needs_set2 { 2 } else { 1 }, if delete && !squeeze { 1 } else { 2 })?;
    let set1 = parse_set(&ops[0])?;
    let set2 = ops.get(1).map(|s| parse_set(s)).transpose()?;
    if set2.as_ref().is_some_and(Vec::is_empty) && !delete {
        return Err(opts::invalid_argument(b""));
    }
    let deleted = if delete { member_table(&set1) } else { [false; 256] };
    let mut table: [u8; 256] = std::array::from_fn(|i| i as u8);
    let squeezed = match &set2 {
        Some(set2) => {
            if !delete {
                let last = set2[set2.len() - 1];
                for (i, &a) in set1.iter().enumerate() {
                    table[usize::from(a)] = set2.get(i).copied().unwrap_or(last);
                }
            }
            member_table(set2)
        }
        None if delete => [false; 256],
        None => member_table(&set1),
    };
    let mut last: Option<u8> = None;
    let mut out = Vec::with_capacity(stream::CHUNK);
    let mut input = stream::open_input(b"-")?;
    stream::each_chunk(&mut input, b"-", |chunk| {
        out.clear();
        for &b in chunk {
            if deleted[usize::from(b)] {
                continue;
            }
            let c = table[usize::from(b)];
            if squeeze && last == Some(c) && squeezed[usize::from(c)] {
                continue;
            }
            last = Some(c);
            out.push(c);
        }
        stream::out(&out);
    })?;
    Ok(0)
}
