//! primes START STOP (spec/full.md): a segmented sieve; candidates beyond
//! the square of the sieving bound are confirmed by Miller–Rabin.

use crate::shared::numconv;
use crate::shared::opts;
use crate::shared::stream;

const BOUND: u64 = 1 << 20;
const SEGMENT: u64 = 1 << 16;

fn mul_mod(a: u64, b: u64, m: u64) -> u64 {
    (u128::from(a) * u128::from(b) % u128::from(m)) as u64
}

fn pow_mod(mut a: u64, mut e: u64, m: u64) -> u64 {
    let mut r = 1;
    while e > 0 {
        if e & 1 == 1 {
            r = mul_mod(r, a, m);
        }
        a = mul_mod(a, a, m);
        e >>= 1;
    }
    r
}

/// Deterministic Miller–Rabin for odd n > 37.
fn is_prime(n: u64) -> bool {
    let s = (n - 1).trailing_zeros();
    let d = (n - 1) >> s;
    [2u64, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37].iter().all(|&a| {
        let mut x = pow_mod(a, d, n);
        x == 1 || x == n - 1 || (1..s).any(|_| {
            x = mul_mod(x, x, n);
            x == n - 1
        })
    })
}

/// The primes below `limit` by the sieve of Eratosthenes.
fn small_primes(limit: u64) -> Vec<u64> {
    let mut composite = vec![false; limit as usize];
    let mut out = Vec::new();
    for i in 2..limit {
        if !composite[i as usize] {
            out.push(i);
            let mut j = i * i;
            while j < limit {
                composite[j as usize] = true;
                j += i;
            }
        }
    }
    out
}

pub fn main(args: &[Vec<u8>]) -> i32 {
    run(args).unwrap_or_else(|status| status)
}

fn run(args: &[Vec<u8>]) -> Result<i32, i32> {
    let p = opts::parse(args, b"")?;
    let ops = p.operands(2, 2)?;
    let num = |s: &[u8]| numconv::parse_count(s).ok_or_else(|| opts::invalid_number(s));
    let (start, stop) = (num(&ops[0])?, num(&ops[1])?);
    if stop < start {
        return Ok(0);
    }
    let bound = BOUND.min(stop.isqrt() + 1).max(2);
    let base = small_primes(bound);
    let mut lo = start.max(2);
    let mut text = String::new();
    while lo <= stop {
        let hi = stop.min(lo.saturating_add(SEGMENT - 1));
        let mut composite = vec![false; (hi - lo + 1) as usize];
        for &p in &base {
            let Some(sq) = p.checked_mul(p).filter(|&sq| sq <= hi) else { break };
            let mut j = sq.max(lo.div_ceil(p) * p);
            while j <= hi {
                composite[(j - lo) as usize] = true;
                j += p;
            }
        }
        for (k, _) in composite.iter().enumerate().filter(|&(_, &c)| !c) {
            let n = lo + k as u64;
            // Survivors above bound² may still have a large factor.
            if n < bound.saturating_mul(bound) || is_prime(n) {
                text.clear();
                text.push_str(&n.to_string());
                text.push('\n');
                stream::out(text.as_bytes());
            }
        }
        if hi == stop {
            break;
        }
        lo = hi + 1;
    }
    Ok(0)
}
