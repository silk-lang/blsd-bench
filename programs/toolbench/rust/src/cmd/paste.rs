//! paste [-s] [-d LIST] [FILE]... (spec/small.md)

use crate::shared::lines;
use crate::shared::opts;
use crate::shared::stream;

/// The delimiters of a LIST; `\0` is the empty delimiter (None).
fn parse_delims(list: &[u8]) -> Result<Vec<Option<u8>>, i32> {
    if list.is_empty() {
        return Err(opts::invalid_argument(b""));
    }
    let mut out = Vec::new();
    let mut it = list.iter();
    while let Some(&b) = it.next() {
        out.push(match b {
            b'\\' => match it.next() {
                Some(b'\\') => Some(b'\\'),
                Some(b'n') => Some(b'\n'),
                Some(b't') => Some(b'\t'),
                Some(b'0') => None,
                _ => return Err(opts::invalid_argument(list)),
            },
            _ => Some(b),
        });
    }
    Ok(out)
}

/// Joins parts with the delimiters used cyclically, then LF.
fn emit<'a>(parts: impl Iterator<Item = &'a [u8]>, delims: &[Option<u8>]) {
    for (j, part) in parts.enumerate() {
        if j > 0 {
            if let Some(d) = delims[(j - 1) % delims.len()] {
                stream::out_byte(d);
            }
        }
        stream::out(part);
    }
    stream::out_byte(b'\n');
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"sd:")?;
    let delims = match p.value(b'd') {
        Some(list) => parse_delims(list)?,
        None => vec![Some(b'\t')],
    };
    let dash = [b"-".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dash[..],
        ops => ops,
    };
    if ops.iter().filter(|op| op.as_slice() == b"-").count() > 1 {
        return Err(opts::invalid_argument(b"-"));
    }
    // Open every operand (reporting each failure) before reading any.
    let opened: Vec<_> = ops.iter().map(|op| stream::open_input(op)).collect();
    let inputs = opened.into_iter().collect::<Result<Vec<_>, _>>()?;
    let mut contents: Vec<Vec<u8>> = Vec::new();
    for (op, mut input) in ops.iter().zip(inputs) {
        contents.push(stream::read_all(&mut input).map_err(|e| stream::fail(op, &e))?);
    }
    let mut files: Vec<_> = contents.iter().map(|data| lines::split(data).map(lines::content)).collect();
    if p.has(b's') {
        for file in files {
            emit(file, &delims);
        }
        return Ok(0);
    }
    loop {
        let row: Vec<Option<&[u8]>> = files.iter_mut().map(Iterator::next).collect();
        if row.iter().all(Option::is_none) {
            return Ok(0);
        }
        emit(row.into_iter().map(|part| part.unwrap_or(b"")), &delims);
    }
}
