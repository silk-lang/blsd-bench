//! cal [MONTH YEAR] (spec/standard.md)

use std::time::{SystemTime, UNIX_EPOCH};

use crate::shared::civil;
use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(0, 2)?;
    let (month, year) = match ops {
        [] => {
            let secs = SystemTime::now().duration_since(UNIX_EPOCH).map_or(0, |d| d.as_secs() as i64);
            let (y, m, _) = civil::civil_from_days(secs.div_euclid(86_400));
            (m, y)
        }
        [_] => return Err(diag::usage("missing operand", b"")),
        [m, y] => {
            let bounded = |s: &[u8], hi: u64| numconv::parse_count(s).filter(|v| (1..=hi).contains(v)).ok_or_else(|| opts::invalid_argument(s));
            (bounded(m, 12)? as u32, bounded(y, 9999)? as i64)
        }
        _ => unreachable!("operands(0, 2)"),
    };
    let title = format!("{} {year}", civil::MONTH_NAMES[month as usize - 1]);
    let mut text = format!("{:pad$}{title}\nSu Mo Tu We Th Fr Sa\n", "", pad = 20usize.saturating_sub(title.len()) / 2);
    let start = civil::weekday(civil::days_from_civil(year, month, 1)) as usize;
    let cells: Vec<Option<u32>> = std::iter::repeat_n(None, start).chain((1..=civil::days_in_month(year, month)).map(Some)).collect();
    for week in cells.chunks(7) {
        let row: Vec<String> = week.iter().map(|d| d.map_or("  ".to_string(), |d| format!("{d:2}"))).collect();
        text += row.join(" ").trim_end_matches(' ');
        text.push('\n');
    }
    stream::out(text.as_bytes());
    Ok(0)
}
