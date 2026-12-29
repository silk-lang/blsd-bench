//! split [-l LINES | -b BYTES] [-a LEN] [FILE [PREFIX]] (spec/standard.md)

use std::ffi::OsStr;
use std::fs;
use std::os::unix::ffi::OsStrExt;

use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

/// The k-th suffix of `width` letters (`aa`, `ab`, ...), None past `zz…`.
fn suffix(mut k: u64, width: u64) -> Option<Vec<u8>> {
    if 26u64.checked_pow(u32::try_from(width).ok()?).is_some_and(|n| k >= n) {
        return None;
    }
    let mut s = vec![b'a'; usize::try_from(width).ok()?];
    for c in s.iter_mut().rev() {
        *c = b'a' + (k % 26) as u8;
        k /= 26;
    }
    Some(s)
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"l:b:a:")?;
    if p.has(b'l') && p.has(b'b') {
        return Err(diag::usage("conflicting options", b""));
    }
    let width = p.number(b'a', 2, numconv::parse_positive)?;
    let by_bytes = p.has(b'b');
    let size = p.number(if by_bytes { b'b' } else { b'l' }, 1000, numconv::parse_positive)?;
    let size = usize::try_from(size).unwrap_or(usize::MAX);
    let ops = p.operands(0, 2)?;
    let op: &[u8] = ops.first().map_or(b"-", |o| o);
    let prefix: &[u8] = ops.get(1).map_or(b"x", |o| o);
    let data = stream::read_input(op)?;
    let pieces: Vec<&[u8]> = if by_bytes {
        data.chunks(size).collect()
    } else {
        // Each piece is the bytes of up to `size` consecutive lines.
        let mut pieces = Vec::new();
        let (mut start, mut count) = (0, 0);
        for (end, _) in data.iter().enumerate().filter(|&(_, &b)| b == b'\n') {
            count += 1;
            if count == size {
                pieces.push(&data[start..=end]);
                (start, count) = (end + 1, 0);
            }
        }
        if start < data.len() {
            pieces.push(&data[start..]);
        }
        pieces
    };
    for (k, piece) in pieces.into_iter().enumerate() {
        let Some(sfx) = suffix(k as u64, width) else {
            diag::error(b"output file suffixes exhausted");
            return Ok(2);
        };
        let name = [prefix, &sfx].concat();
        fs::write(OsStr::from_bytes(&name), piece).map_err(|e| stream::fail(&name, &e))?;
    }
    Ok(0)
}
