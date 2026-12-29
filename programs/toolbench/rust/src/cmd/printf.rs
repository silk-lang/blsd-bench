//! printf FORMAT [ARG]... (spec/standard.md). Option parsing does not
//! apply.

use crate::shared::diag;
use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

struct Printf<'a> {
    args: &'a [Vec<u8>],
    next: usize,
    status: i32,
}

impl<'a> Printf<'a> {
    fn arg(&mut self) -> Option<&'a [u8]> {
        let a = self.args.get(self.next)?;
        self.next += 1;
        Some(a)
    }

    fn int_arg(&mut self) -> i64 {
        match self.arg() {
            None | Some(b"") => 0,
            Some(a) => numconv::parse_int(a).unwrap_or_else(|| {
                diag::usage("invalid number: ", a);
                self.status = 2;
                0
            }),
        }
    }

    /// One pass over the format; Err(2) after an invalid directive.
    fn pass(&mut self, f: &[u8]) -> Result<(), i32> {
        let n = f.len();
        let mut k = 0;
        while k < n {
            let c = f[k];
            if c == b'\\' {
                let esc = match f.get(k + 1) {
                    Some(b'\\') => Some(b'\\'),
                    Some(b'a') => Some(7),
                    Some(b'b') => Some(8),
                    Some(b'f') => Some(12),
                    Some(b'n') => Some(b'\n'),
                    Some(b'r') => Some(b'\r'),
                    Some(b't') => Some(b'\t'),
                    Some(b'v') => Some(11),
                    Some(b'"') => Some(b'"'),
                    _ => None,
                };
                if let Some(e) = esc {
                    stream::out_byte(e);
                    k += 2;
                } else if f.get(k + 1).is_some_and(|d| (b'0'..=b'7').contains(d)) {
                    let digits = f[k + 1..].iter().take(3).take_while(|d| (b'0'..=b'7').contains(d)).count();
                    let v = f[k + 1..k + 1 + digits].iter().fold(0u32, |v, &d| v * 8 + u32::from(d - b'0'));
                    stream::out_byte(v as u8);
                    k += 1 + digits;
                } else {
                    stream::out_byte(b'\\');
                    k += 1;
                }
                continue;
            }
            if c != b'%' {
                let end = f[k..].iter().position(|&b| b == b'\\' || b == b'%').map_or(n, |i| k + i);
                stream::out(&f[k..end]);
                k = end;
                continue;
            }
            let start = k;
            k += 1;
            let flags_end = k + f[k..].iter().take_while(|b| b"-0 +".contains(b)).count();
            let flags = &f[k..flags_end];
            k = flags_end;
            let digits = |k: usize| k + f[k..].iter().take_while(|b| b.is_ascii_digit()).count();
            let w_end = digits(k);
            let width_s = &f[k..w_end];
            k = w_end;
            let mut prec = None;
            if f.get(k) == Some(&b'.') {
                let p_end = digits(k + 1);
                let prec_s = &f[k + 1..p_end];
                k = if prec_s.len() > 18 { n } else { p_end };
                prec = Some(numconv::parse_count(prec_s).unwrap_or(0));
            }
            let conv = f.get(k).copied().filter(|c| b"sdiuxXoc%".contains(c));
            let Some(conv) = conv.filter(|_| width_s.len() <= 18) else {
                return Err(opts::invalid_argument(&f[start..(k + 1).min(n)]));
            };
            k += 1;
            let width = numconv::parse_count(width_s).unwrap_or(0);
            let left = flags.contains(&b'-');
            match conv {
                b'%' => stream::out_byte(b'%'),
                b's' | b'c' => {
                    let a = self.arg().unwrap_or(b"");
                    let body = if conv == b'c' {
                        &a[..a.len().min(1)]
                    } else {
                        &a[..prec.map_or(a.len(), |p| a.len().min(usize::try_from(p).unwrap_or(usize::MAX)))]
                    };
                    pad(b' ', width, body.len(), left, &[], body);
                }
                _ => {
                    let v = self.int_arg();
                    let (sign, digits): (&[u8], String) = match conv {
                        b'd' | b'i' => {
                            let sign: &[u8] = if v < 0 {
                                b"-"
                            } else if flags.contains(&b'+') {
                                b"+"
                            } else if flags.contains(&b' ') {
                                b" "
                            } else {
                                b""
                            };
                            (sign, v.unsigned_abs().to_string())
                        }
                        b'u' => (b"", (v as u64).to_string()),
                        b'x' => (b"", format!("{:x}", v as u64)),
                        b'X' => (b"", format!("{:X}", v as u64)),
                        _ => (b"", format!("{:o}", v as u64)),
                    };
                    let zeros = prec.map_or(0, |p| p.saturating_sub(digits.len() as u64));
                    let body_len = (sign.len() + digits.len()) as u64 + zeros;
                    let fill = if flags.contains(&b'0') && prec.is_none() && !left { b'0' } else { b' ' };
                    let mut body = Vec::new();
                    body.extend(std::iter::repeat_n(b'0', usize::try_from(zeros).unwrap_or(usize::MAX)));
                    body.extend_from_slice(digits.as_bytes());
                    pad(fill, width, body_len as usize, left, sign, &body);
                }
            }
        }
        Ok(())
    }
}

/// sign + body padded to width: on the right with `left`, else on the
/// left with `fill` (zeros go between the sign and the body).
fn pad(fill: u8, width: u64, len: usize, left: bool, sign: &[u8], body: &[u8]) {
    let n = width.saturating_sub(len as u64);
    if left {
        stream::out(sign);
        stream::out(body);
        stream::out_repeat(b' ', n);
    } else if fill == b'0' {
        stream::out(sign);
        stream::out_repeat(b'0', n);
        stream::out(body);
    } else {
        stream::out_repeat(b' ', n);
        stream::out(sign);
        stream::out(body);
    }
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let Some(format) = args.get(1) else {
        return Err(diag::usage("missing operand", b""));
    };
    let mut p = Printf { args: &args[2..], next: 0, status: 0 };
    loop {
        let before = p.next;
        p.pass(format)?;
        if p.next >= p.args.len() || p.next == before {
            return Ok(p.status);
        }
    }
}
