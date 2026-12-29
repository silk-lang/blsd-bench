//! date [-u] [-d @EPOCH] [+FORMAT] (spec/standard.md): UTC only.

use std::io::Write;
use std::time::{SystemTime, UNIX_EPOCH};

use crate::shared::civil;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn now() -> i64 {
    match SystemTime::now().duration_since(UNIX_EPOCH) {
        Ok(d) => d.as_secs() as i64,
        Err(e) => -(e.duration().as_secs_f64().ceil() as i64),
    }
}

/// The broken-down UTC time of an epoch second.
struct Time {
    t: i64,
    year: i64,
    month: u32,
    day: u32,
    yday: i64,
    weekday: usize,
    secs: i64,
}

impl Time {
    fn new(t: i64) -> Self {
        let days = t.div_euclid(86_400);
        let (year, month, day) = civil::civil_from_days(days);
        let yday = days - civil::days_from_civil(year, 1, 1) + 1;
        Time { t, year, month, day, yday, weekday: civil::weekday(days) as usize, secs: t.rem_euclid(86_400) }
    }

    /// Expands FORMAT; unknown directives are copied.
    fn format(&self, f: &[u8], out: &mut Vec<u8>) {
        let mut i = 0;
        while i < f.len() {
            match f.get(i + 1).filter(|_| f[i] == b'%') {
                Some(&d) => {
                    if !self.directive(d, out) {
                        out.extend_from_slice(&f[i..i + 2]);
                    }
                    i += 2;
                }
                None => {
                    out.push(f[i]);
                    i += 1;
                }
            }
        }
    }

    fn directive(&self, d: u8, out: &mut Vec<u8>) -> bool {
        let (hh, mm, ss) = (self.secs / 3600, self.secs / 60 % 60, self.secs % 60);
        let day_name = civil::DAY_NAMES[self.weekday];
        let month_name = civil::MONTH_NAMES[self.month as usize - 1];
        let composite: &[u8] = match d {
            b'F' => b"%Y-%m-%d",
            b'T' => b"%H:%M:%S",
            b'D' => b"%m/%d/%y",
            _ => b"",
        };
        if !composite.is_empty() {
            self.format(composite, out);
            return true;
        }
        let _ = match d {
            b'Y' => write!(out, "{:04}", self.year),
            b'y' => write!(out, "{:02}", self.year % 100),
            b'm' => write!(out, "{:02}", self.month),
            b'd' => write!(out, "{:02}", self.day),
            b'H' => write!(out, "{hh:02}"),
            b'M' => write!(out, "{mm:02}"),
            b'S' => write!(out, "{ss:02}"),
            b'e' => write!(out, "{:2}", self.day),
            b'j' => write!(out, "{:03}", self.yday),
            b'a' => write!(out, "{}", &day_name[..3]),
            b'A' => write!(out, "{day_name}"),
            b'b' => write!(out, "{}", &month_name[..3]),
            b'B' => write!(out, "{month_name}"),
            b'u' => write!(out, "{}", if self.weekday == 0 { 7 } else { self.weekday }),
            b'w' => write!(out, "{}", self.weekday),
            b's' => write!(out, "{}", self.t),
            b'Z' => write!(out, "UTC"),
            b'n' => out.write_all(b"\n"),
            b't' => out.write_all(b"\t"),
            b'%' => out.write_all(b"%"),
            _ => return false,
        };
        true
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"ud:")?;
    let ops = p.operands(0, 1)?;
    let format: &[u8] = match ops.first() {
        Some(op) => op.strip_prefix(b"+").ok_or_else(|| opts::invalid_argument(op))?,
        None => b"%a %b %e %H:%M:%S UTC %Y",
    };
    let t = match p.value(b'd') {
        Some(v) => v
            .strip_prefix(b"@")
            .and_then(numconv::parse_int)
            .filter(|t| (civil::MIN_EPOCH..=civil::MAX_EPOCH).contains(t))
            .ok_or_else(|| opts::invalid_argument(v))?,
        None => now(),
    };
    let mut text = Vec::new();
    Time::new(t).format(format, &mut text);
    text.push(b'\n');
    stream::out(&text);
    Ok(0)
}
