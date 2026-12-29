//! sleep SECONDS (spec/standard.md): 1-18 digits, optionally `.` and 1-9
//! digits.

use std::thread;
use std::time::Duration;

use crate::shared::opts;

fn parse(s: &[u8]) -> Option<Duration> {
    let digits = |d: &[u8], max: usize| !d.is_empty() && d.len() <= max && d.iter().all(u8::is_ascii_digit);
    let (whole, frac) = match s.iter().position(|&b| b == b'.') {
        Some(i) => (&s[..i], Some(&s[i + 1..])),
        None => (s, None),
    };
    if !digits(whole, 18) || frac.is_some_and(|f| !digits(f, 9)) {
        return None;
    }
    let num = |d: &[u8]| d.iter().fold(0u64, |v, &c| v * 10 + u64::from(c - b'0'));
    let nanos = frac.map_or(0, |f| num(f) * 10u64.pow(9 - f.len() as u32));
    Some(Duration::new(num(whole), nanos as u32))
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let s = &p.operands(1, 1)?[0];
    thread::sleep(parse(s).ok_or_else(|| opts::invalid_number(s))?);
    Ok(0)
}
