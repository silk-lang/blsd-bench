//! factor [NUMBER]... (spec/full.md): prime factors by Miller–Rabin and
//! Pollard's rho.

use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

fn mul_mod(a: u64, b: u64, m: u64) -> u64 {
    (u128::from(a) * u128::from(b) % u128::from(m)) as u64
}

fn pow_mod(mut a: u64, mut e: u64, m: u64) -> u64 {
    let mut r = 1;
    a %= m;
    while e > 0 {
        if e & 1 == 1 {
            r = mul_mod(r, a, m);
        }
        a = mul_mod(a, a, m);
        e >>= 1;
    }
    r
}

/// Deterministic Miller–Rabin for 64-bit n.
fn is_prime(n: u64) -> bool {
    const BASES: [u64; 12] = [2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37];
    if n < 2 {
        return false;
    }
    if let Some(&p) = BASES.iter().find(|&&p| n.is_multiple_of(p)) {
        return n == p;
    }
    let s = (n - 1).trailing_zeros();
    let d = (n - 1) >> s;
    BASES.iter().all(|&a| {
        let mut x = pow_mod(a, d, n);
        if x == 1 || x == n - 1 {
            return true;
        }
        (1..s).any(|_| {
            x = mul_mod(x, x, n);
            x == n - 1
        })
    })
}

fn gcd(mut a: u64, mut b: u64) -> u64 {
    while b != 0 {
        (a, b) = (b, a % b);
    }
    a
}

/// A non-trivial factor of an odd composite n (Brent's variant).
fn rho(n: u64) -> u64 {
    for c in 1.. {
        let f = |x: u64| (mul_mod(x, x, n) + c) % n;
        let (mut x, mut y, mut d) = (2, 2, 1);
        while d == 1 {
            x = f(x);
            y = f(f(y));
            d = gcd(x.abs_diff(y), n);
        }
        if d != n {
            return d;
        }
    }
    unreachable!()
}

fn factors(mut n: u64, out: &mut Vec<u64>) {
    if n < 2 {
        return;
    }
    for p in [2, 3, 5, 7, 11, 13] {
        while n.is_multiple_of(p) && n > 1 {
            out.push(p);
            n /= p;
        }
    }
    let mut stack = vec![n];
    while let Some(m) = stack.pop() {
        if m == 1 {
            continue;
        }
        if is_prime(m) {
            out.push(m);
        } else {
            let d = rho(m);
            stack.extend([d, m / d]);
        }
    }
    out.sort_unstable();
}

fn factor(word: &[u8]) -> bool {
    let Some(n) = numconv::parse_count(word) else {
        opts::invalid_number(word);
        return false;
    };
    let mut fs = Vec::new();
    factors(n, &mut fs);
    let mut line = format!("{n}:");
    for f in fs {
        line += &format!(" {f}");
    }
    line.push('\n');
    stream::out(line.as_bytes());
    true
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(0, usize::MAX)?;
    let mut ok = true;
    if ops.is_empty() {
        let data = stream::read_input(b"-")?;
        for word in data.split(|b| b.is_ascii_whitespace() || *b == 0x0b).filter(|w| !w.is_empty()) {
            ok &= factor(word);
        }
    } else {
        for op in ops {
            ok &= factor(op);
        }
    }
    Ok(if ok { 0 } else { 2 })
}
