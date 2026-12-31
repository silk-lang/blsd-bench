//! The `trace` command (spec/m4.md section 2): a batch of lookups, ranges
//! and scripts run in one session, with the output bytes hashed instead of
//! printed.

use crate::btree::Db;
use crate::exec::{Engine, Fnv};
use crate::format::table_id;
use crate::pager::Stats;
use crate::plan::Access;
use crate::{fail, parser, Error, Result};
use std::time::Instant;

/// The result of a successful trace.
pub struct Outcome {
    pub digest: u64,
    pub rows: u64,
    pub ops: usize,
    pub batch_ns: u128,
    /// Per-operation durations, when requested.
    pub lat: Vec<u64>,
    pub stats: Stats,
}

fn bad_op(line: usize) -> Error {
    fail(2, format!("trace at line {line}: bad op"))
}

/// Parses a trace key: decimal i64 with an optional `-`.
fn key(s: &[u8]) -> Option<i64> {
    let (neg, body) = match s.split_first() {
        Some((b'-', rest)) => (true, rest),
        _ => (false, s),
    };
    if body.is_empty() {
        return None;
    }
    let mut v: i64 = 0;
    for &c in body {
        if !c.is_ascii_digit() {
            return None;
        }
        let d = (c - b'0') as i64;
        v = v.checked_mul(10)?;
        v = if neg { v.checked_sub(d)? } else { v.checked_add(d)? };
    }
    Some(v)
}

/// Parses an `L` or `R` line into its table and access path.
fn access_op(line: &[u8]) -> Option<(usize, Access)> {
    let mut f = line.split(|&b| b == b' ');
    let op = f.next()?;
    let t = table_id(std::str::from_utf8(f.next()?).ok()?)?;
    let a = match op {
        b"L" => Access::Lookup(key(f.next()?)?),
        b"R" => Access::Range(key(f.next()?)?, key(f.next()?)?),
        _ => return None,
    };
    f.next().is_none().then_some((t, a))
}

/// Checks the trace text before the database is opened.
pub fn check_text(text: &[u8]) -> Result<()> {
    if text.last().is_some_and(|&b| b != b'\n') {
        return Err(bad_op(1));
    }
    Ok(())
}

/// Runs the trace `text` (already checked by `check_text`) against `db`.
/// With `latencies`, records one duration per operation.
pub fn run(db: Db, text: &[u8], latencies: bool) -> Result<Outcome> {
    let ops = text.iter().filter(|&&b| b == b'\n').count();
    let mut lat: Vec<u64> = if latencies { vec![0; ops] } else { Vec::new() };
    let mut eng = Engine::new(db, Fnv::default());
    let lines = text.strip_suffix(b"\n").unwrap_or(text);
    let start = Instant::now();
    let mut prev = start;
    if !text.is_empty() {
        for (i, line) in lines.split(|&b| b == b'\n').enumerate() {
            let n = i + 1;
            if let Some(script) = line.strip_prefix(b"Q ") {
                let sql = std::str::from_utf8(script).map_err(|_| bad_op(n))?;
                let r = parser::parse(sql).and_then(|stmts| eng.exec(&stmts));
                r.map_err(|e| match e.code {
                    1 => fail(1, format!("trace at line {n}: {}", e.msg)),
                    _ => e,
                })?;
            } else {
                let (t, a) = access_op(line).ok_or_else(|| bad_op(n))?;
                eng.access(t, a)?;
            }
            eng.output();
            if latencies {
                let now = Instant::now();
                lat[i] = (now - prev).as_nanos() as u64;
                prev = now;
            }
        }
    }
    let end = if latencies { prev } else { Instant::now() };
    let batch_ns = (end - start).as_nanos();
    let (digest, rows) = {
        let f = eng.output();
        (f.hash, f.lines)
    };
    Ok(Outcome { digest, rows, ops, batch_ns, lat, stats: eng.db.pager.close()? })
}
