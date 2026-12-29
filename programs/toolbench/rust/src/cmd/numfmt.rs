//! numfmt [-f UNIT] [-t UNIT] [NUMBER]... (spec/full.md): exact unit
//! conversion with rounding away from zero.

use crate::shared::lines::{self, Lines};
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Unit {
    None,
    Si,
    Iec,
    IecI,
}

impl Unit {
    fn parse(s: &[u8]) -> Option<Unit> {
        Some(match s {
            b"none" => Unit::None,
            b"si" => Unit::Si,
            b"iec" => Unit::Iec,
            b"iec-i" => Unit::IecI,
            _ => return None,
        })
    }

    fn base(self) -> u64 {
        if self == Unit::Si { 1000 } else { 1024 }
    }

    fn suffix(self, p: usize) -> &'static str {
        const IEC_I: [&str; 7] = ["", "Ki", "Mi", "Gi", "Ti", "Pi", "Ei"];
        const LETTERS: [&str; 7] = ["", "K", "M", "G", "T", "P", "E"];
        if self == Unit::IecI { IEC_I[p] } else { LETTERS[p] }
    }
}

/// An unsigned integer of 256 bits, little-endian 64-bit limbs: enough
/// for 10^27 (digits and 9 decimals) times 1024^6.
#[derive(Clone, Copy, PartialEq, Eq)]
struct U256([u64; 4]);

impl U256 {
    fn from(v: u128) -> Self {
        U256([v as u64, (v >> 64) as u64, 0, 0])
    }

    fn mul(self, m: u64) -> Self {
        let mut out = [0u64; 4];
        let mut carry = 0u128;
        for (o, &limb) in out.iter_mut().zip(&self.0) {
            let v = u128::from(limb) * u128::from(m) + carry;
            *o = v as u64;
            carry = v >> 64;
        }
        U256(out)
    }

    /// ceil(self / d).
    fn div_ceil(self, d: u64) -> Self {
        let mut out = [0u64; 4];
        let mut rem = 0u128;
        for i in (0..4).rev() {
            let cur = (rem << 64) | u128::from(self.0[i]);
            out[i] = (cur / u128::from(d)) as u64;
            rem = cur % u128::from(d);
        }
        let mut q = U256(out);
        if rem != 0 {
            q = q.add(1);
        }
        q
    }

    fn add(self, v: u64) -> Self {
        let mut out = self.0;
        let mut carry = v;
        for limb in &mut out {
            let (s, c) = limb.overflowing_add(carry);
            *limb = s;
            carry = u64::from(c);
        }
        U256(out)
    }

    fn cmp_key(&self) -> [u64; 4] {
        let mut k = self.0;
        k.reverse();
        k
    }

    fn ge(&self, other: &Self) -> bool {
        self.cmp_key() >= other.cmp_key()
    }

    /// The value, which callers keep below 2^128.
    fn low(self) -> u128 {
        u128::from(self.0[0]) | u128::from(self.0[1]) << 64
    }
}

const SCALE: u64 = 1_000_000_000;

/// A NUMBER as (negative, |value| * 10^9).
fn parse(s: &[u8], from: Unit) -> Option<(bool, U256)> {
    let (neg, body) = match s.strip_prefix(b"-") {
        Some(rest) => (true, rest),
        None => (false, s),
    };
    let int_len = body.iter().take_while(|b| b.is_ascii_digit()).count();
    let int = numconv::parse_count(&body[..int_len])?;
    let mut rest = &body[int_len..];
    let mut frac = 0u64;
    if let Some(after) = rest.strip_prefix(b".") {
        let n = after.iter().take_while(|b| b.is_ascii_digit()).count();
        if n == 0 || n > 9 {
            return None;
        }
        frac = numconv::parse_count(&after[..n])? * 10u64.pow(9 - n as u32);
        rest = &after[n..];
    }
    let mut value = U256::from(u128::from(int) * u128::from(SCALE) + u128::from(frac));
    if !rest.is_empty() {
        let p = (1..=6).find(|&p| from != Unit::None && rest == from.suffix(p).as_bytes())?;
        for _ in 0..p {
            value = value.mul(from.base());
        }
    }
    Some((neg, value))
}

fn format(neg: bool, x: U256, to: Unit) -> String {
    let sign = if neg && x != U256::from(0) { "-" } else { "" };
    let base = to.base();
    let scaled_base = U256::from(u128::from(SCALE)).mul(base);
    if to == Unit::None || !x.ge(&scaled_base) {
        return format!("{sign}{}", x.div_ceil(SCALE).low());
    }
    let mut p = 1;
    let mut power = scaled_base;
    while p < 6 && x.ge(&power.mul(base)) {
        power = power.mul(base);
        p += 1;
    }
    // q = x / B^p, as x / (10^9 B^p); divided in steps (ceil composes).
    let ceil_q = |m: u64| {
        let mut v = x.mul(m).div_ceil(SCALE);
        for _ in 0..p {
            v = v.div_ceil(base);
        }
        v.low()
    };
    if !x.ge(&power.mul(10)) {
        let tenths = ceil_q(10);
        if tenths >= 100 {
            return format!("{sign}10{}", to.suffix(p));
        }
        return format!("{sign}{}.{}{}", tenths / 10, tenths % 10, to.suffix(p));
    }
    let q = ceil_q(1);
    if u128::from(base) <= q && p < 6 {
        return format!("{sign}1.0{}", to.suffix(p + 1));
    }
    format!("{sign}{q}{}", to.suffix(p))
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"f:t:")?;
    let unit = |c: u8| match p.value(c) {
        None => Ok(Unit::None),
        Some(v) => Unit::parse(v).ok_or_else(|| opts::invalid_argument(v)),
    };
    let (from, to) = (unit(b'f')?, unit(b't')?);
    let convert = |s: &[u8]| -> Result<(), i32> {
        let (neg, x) = parse(s, from).ok_or_else(|| opts::invalid_number(s))?;
        stream::out(format(neg, x, to).as_bytes());
        stream::out_byte(b'\n');
        Ok(())
    };
    let ops = p.operands(0, usize::MAX)?;
    if ops.is_empty() {
        let mut lines = Lines::open(b"-")?;
        while let Some(line) = lines.next_line()? {
            convert(lines::content(line))?;
        }
    } else {
        ops.iter().try_for_each(|op| convert(op))?;
    }
    Ok(0)
}
