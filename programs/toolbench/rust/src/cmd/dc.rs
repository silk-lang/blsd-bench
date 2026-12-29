//! dc [FILE]... (spec/full.md 6): a stack calculator on signed 64-bit
//! integers.

use std::collections::HashMap;

use crate::shared::{diag, opts, stream};

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

/// The inputs as one byte stream; each operand is read when reached.
struct Source<'a> {
    ops: std::slice::Iter<'a, Vec<u8>>,
    buf: Vec<u8>,
    pos: usize,
    failed: bool,
}

impl Source<'_> {
    fn peek(&mut self) -> Option<u8> {
        while self.pos >= self.buf.len() {
            let op = self.ops.next()?;
            self.buf = stream::read_input(op).unwrap_or_else(|_| {
                self.failed = true;
                Vec::new()
            });
            self.pos = 0;
        }
        Some(self.buf[self.pos])
    }

    fn next(&mut self) -> Option<u8> {
        let c = self.peek()?;
        self.pos += 1;
        Some(c)
    }
}

fn isqrt(n: i64) -> i64 {
    let mut r = (n as f64).sqrt() as i64;
    while r * r > n {
        r -= 1;
    }
    while (r + 1).checked_mul(r + 1).is_some_and(|s| s <= n) {
        r += 1;
    }
    r
}

/// Truncating quotient of a by b (b != 0).
fn tdiv(a: i128, b: i128) -> i128 {
    let q = a.abs() / b.abs();
    if (a < 0) == (b < 0) {
        q
    } else {
        -q
    }
}

fn binary(op: u8, a: i64, b: i64) -> Result<i64, &'static str> {
    if (op == b'/' || op == b'%') && b == 0 {
        return Err("division by zero");
    }
    if op == b'^' && b < 0 {
        return Err("negative exponent");
    }
    let (x, y) = (i128::from(a), i128::from(b));
    let r = match op {
        b'+' => x + y,
        b'-' => x - y,
        b'*' => x * y,
        b'/' => tdiv(x, y),
        b'%' => x - y * tdiv(x, y),
        _ => match a {
            0 | 1 => {
                if b == 0 {
                    1
                } else {
                    x
                }
            }
            -1 => {
                if b % 2 == 0 {
                    1
                } else {
                    -1
                }
            }
            _ => match u32::try_from(b).ok().filter(|&e| e <= 64).and_then(|e| a.checked_pow(e)) {
                Some(v) => i128::from(v),
                None => return Err("integer overflow"),
            },
        },
    };
    i64::try_from(r).map_err(|_| "integer overflow")
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let dash = [b"-".to_vec()];
    let ops = match p.operands(0, usize::MAX)? {
        [] => &dash[..],
        ops => ops,
    };
    let mut src = Source { ops: ops.iter(), buf: Vec::new(), pos: 0, failed: false };
    let mut stack: Vec<i64> = Vec::new();
    let mut regs: HashMap<u8, i64> = HashMap::new();
    let mut errors = false;
    let mut err = |msg: &[u8]| {
        diag::error(msg);
        errors = true;
    };
    let print = |v: i64, lf: bool| {
        stream::out(v.to_string().as_bytes());
        if lf {
            stream::out_byte(b'\n');
        }
    };
    while let Some(c) = src.next() {
        match c {
            b' ' | b'\t' | b'\n' => {}
            b'0'..=b'9' | b'_' => {
                let mut digits = Vec::new();
                if c != b'_' {
                    digits.push(c);
                }
                while let Some(d) = src.peek().filter(u8::is_ascii_digit) {
                    digits.push(d);
                    src.pos += 1;
                }
                if digits.is_empty() {
                    err(b"unknown command: _");
                    continue;
                }
                // Leading zeros aside, more than 19 digits never fit.
                let start = digits.iter().position(|&d| d != b'0').unwrap_or(digits.len());
                let sig = &digits[start..];
                let v = if sig.len() > 19 {
                    None
                } else {
                    let mag = sig.iter().fold(0i128, |v, &d| v * 10 + i128::from(d - b'0'));
                    i64::try_from(if c == b'_' { -mag } else { mag }).ok()
                };
                match v {
                    Some(v) => stack.push(v),
                    None => err(b"integer overflow"),
                }
            }
            b'+' | b'-' | b'*' | b'/' | b'%' | b'^' => {
                if stack.len() < 2 {
                    err(b"stack empty");
                    continue;
                }
                let (a, b) = (stack[stack.len() - 2], stack[stack.len() - 1]);
                match binary(c, a, b) {
                    Ok(r) => {
                        stack.truncate(stack.len() - 2);
                        stack.push(r);
                    }
                    Err(msg) => err(msg.as_bytes()),
                }
            }
            b'v' => match stack.last_mut() {
                None => err(b"stack empty"),
                Some(top) if *top < 0 => err(b"square root of negative number"),
                Some(top) => *top = isqrt(*top),
            },
            b'p' | b'n' | b'd' => match stack.last().copied() {
                None => err(b"stack empty"),
                Some(top) => match c {
                    b'p' => print(top, true),
                    b'n' => {
                        stack.pop();
                        print(top, false);
                    }
                    _ => stack.push(top),
                },
            },
            b'f' => stack.iter().rev().for_each(|&v| print(v, true)),
            b'c' => stack.clear(),
            b'r' => {
                let n = stack.len();
                if n < 2 {
                    err(b"stack empty");
                } else {
                    stack.swap(n - 1, n - 2);
                }
            }
            b'z' => stack.push(stack.len() as i64),
            b's' | b'l' => {
                let Some(r) = src.next() else {
                    err(&[&b"unknown command: "[..], &[c]].concat());
                    break;
                };
                if c == b'l' {
                    stack.push(regs.get(&r).copied().unwrap_or(0));
                } else if let Some(v) = stack.pop() {
                    regs.insert(r, v);
                } else {
                    err(b"stack empty");
                }
            }
            b'q' => break,
            _ => err(&[&b"unknown command: "[..], &[c]].concat()),
        }
    }
    Ok(if errors || src.failed { 2 } else { 0 })
}
