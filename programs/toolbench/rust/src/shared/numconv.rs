//! Count parsing (spec/m1.md 1.5, spec/small.md 1).

/// A count: 1 to 18 ASCII digits.
pub fn parse_count(s: &[u8]) -> Option<u64> {
    if s.is_empty() || s.len() > 18 || !s.iter().all(u8::is_ascii_digit) {
        return None;
    }
    Some(s.iter().fold(0, |v, &d| v * 10 + u64::from(d - b'0')))
}

/// A count that must be at least 1.
pub fn parse_positive(s: &[u8]) -> Option<u64> {
    parse_count(s).filter(|&n| n > 0)
}

/// An integer (spec/standard.md 1): an optional `-` and 1 to 18 digits.
pub fn parse_int(s: &[u8]) -> Option<i64> {
    match s.strip_prefix(b"-") {
        Some(body) => parse_count(body).map(|v| -(v as i64)),
        None => parse_count(s).map(|v| v as i64),
    }
}

/// A size (spec/full.md 1): a count with an optional `K`, `M` or `G`
/// suffix (powers of 1024); the product must be below 2^63.
pub fn parse_size(s: &[u8]) -> Option<u64> {
    let (body, mult) = match s.last() {
        Some(b'K') => (&s[..s.len() - 1], 1u64 << 10),
        Some(b'M') => (&s[..s.len() - 1], 1 << 20),
        Some(b'G') => (&s[..s.len() - 1], 1 << 30),
        _ => (s, 1),
    };
    parse_count(body).and_then(|v| v.checked_mul(mult)).filter(|&v| v < 1 << 63)
}
