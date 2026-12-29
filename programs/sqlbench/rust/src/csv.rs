//! CSV loading into the B+ trees (spec/m2.md section 2).

use crate::btree::Db;
use crate::format::{CUSTOMERS, NCOLS, ORDERS, TABLES};
use crate::{fail, Result};

/// Parses `-?[0-9]+` fitting in i64 at `d[*pos..]`, terminated by `end`
/// (consumed).
fn parse_field(d: &[u8], pos: &mut usize, end: u8) -> Option<i64> {
    let mut i = *pos;
    let neg = i < d.len() && d[i] == b'-';
    if neg {
        i += 1;
    }
    let limit: u64 = if neg { i64::MAX as u64 + 1 } else { i64::MAX as u64 };
    let mut mag: u64 = 0;
    let start = i;
    while i < d.len() && d[i].is_ascii_digit() {
        let dig = (d[i] - b'0') as u64;
        if mag > (limit - dig) / 10 {
            return None;
        }
        mag = mag * 10 + dig;
        i += 1;
    }
    if i == start || i >= d.len() || d[i] != end {
        return None;
    }
    *pos = i + 1;
    Some(if neg { (mag as i64).wrapping_neg() } else { mag as i64 })
}

/// Parses a whole command-line integer (`-?[0-9]+`, fitting i64).
pub fn parse_i64(s: &str) -> Option<i64> {
    let mut d = s.as_bytes().to_vec();
    d.push(0);
    let mut pos = 0;
    let v = parse_field(&d, &mut pos, 0)?;
    (pos == d.len()).then_some(v)
}

/// Reads a CSV file into memory.
pub fn read_file(path: &str) -> Result<Vec<u8>> {
    std::fs::read(path).map_err(|_| fail(2, format!("io: cannot read {path}")))
}

/// Inserts the rows of CSV text `d` into table `t` in file order, checking
/// each row in the order of spec/m2.md section 2.
pub fn insert_csv(db: &mut Db, t: usize, d: &[u8]) -> Result<()> {
    let def = &TABLES[t];
    let err = |line: u64, msg: &str| fail(2, format!("csv {} at line {line}: {msg}", def.name));
    if !d.starts_with(def.csv_header) {
        return Err(err(1, "bad header"));
    }
    let mut pos = def.csv_header.len();
    let mut line: u64 = 1;
    let mut row = [0i64; NCOLS];
    let row = &mut row[..def.cols];
    while pos < d.len() {
        line += 1;
        let last = row.len() - 1;
        for (c, v) in row.iter_mut().enumerate() {
            let end = if c == last { b'\n' } else { b',' };
            *v = parse_field(d, &mut pos, end).ok_or_else(|| err(line, "bad field"))?;
        }
        if row[0] < 1 {
            return Err(err(line, "id must be positive"));
        }
        if t == ORDERS && db.lookup(CUSTOMERS, row[1])?.is_none() {
            return Err(err(line, "unknown customer"));
        }
        if !db.insert(t, row)? {
            return Err(err(line, "duplicate id"));
        }
    }
    Ok(())
}
