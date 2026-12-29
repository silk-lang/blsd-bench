//! column [-t] [-s SEPS] [-o OSEP] [-c WIDTH] [FILE] (spec/full.md)

use crate::shared::diag;
use crate::shared::lines;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ts:o:c:")?;
    let table = p.has(b't');
    if !table && (p.has(b's') || p.has(b'o')) {
        return Err(diag::usage("missing option", b""));
    }
    let width = p.number(b'c', 80, numconv::parse_positive)?;
    if p.value(b's') == Some(b"") {
        return Err(opts::invalid_argument(b""));
    }
    let data = stream::read_input(p.single_input()?)?;
    let entries: Vec<&[u8]> = lines::split(&data).map(lines::content).filter(|l| !l.is_empty()).collect();
    if table {
        let seps = p.value(b's').unwrap_or(b" \t");
        let osep = p.value(b'o').unwrap_or(b"  ");
        let rows: Vec<Vec<&[u8]>> =
            entries.iter().map(|l| l.split(|b| seps.contains(b)).filter(|f| !f.is_empty()).collect::<Vec<_>>())
            .filter(|r| !r.is_empty())
            .collect();
        let mut widths: Vec<usize> = Vec::new();
        for row in &rows {
            for (i, f) in row.iter().enumerate() {
                if i == widths.len() {
                    widths.push(0);
                }
                widths[i] = widths[i].max(f.len());
            }
        }
        for row in rows {
            for (i, f) in row.iter().enumerate() {
                if i > 0 {
                    stream::out(osep);
                }
                stream::out(f);
                if i + 1 < row.len() {
                    stream::out_repeat(b' ', (widths[i] - f.len()) as u64);
                }
            }
            stream::out_byte(b'\n');
        }
        return Ok(0);
    }
    if entries.is_empty() {
        return Ok(0);
    }
    let longest = entries.iter().map(|e| e.len()).max().unwrap_or(0) as u64;
    let w = longest.div_ceil(8) * 8;
    let columns = (width / w.max(1)).max(1) as usize;
    let rows = entries.len().div_ceil(columns);
    for r in 0..rows {
        let row: Vec<&[u8]> = (0..columns).filter_map(|c| entries.get(c * rows + r).copied()).collect();
        for (i, e) in row.iter().enumerate() {
            stream::out(e);
            if i + 1 < row.len() {
                stream::out_repeat(b' ', w - e.len() as u64);
            }
        }
        stream::out_byte(b'\n');
    }
    Ok(0)
}
