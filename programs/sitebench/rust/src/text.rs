//! Byte spans, UTF-8 validation, line splitting and space/tab trimming.

/// A half-open byte range into a source buffer.
#[derive(Clone, Copy, Debug, Default, PartialEq, Eq)]
pub struct Span {
    pub start: usize,
    pub end: usize,
}

impl Span {
    pub fn new(start: usize, end: usize) -> Span {
        Span { start, end }
    }
    pub fn len(self) -> usize {
        self.end - self.start
    }
    pub fn is_empty(self) -> bool {
        self.end == self.start
    }
    pub fn of(self, data: &[u8]) -> &[u8] {
        &data[self.start..self.end]
    }
}

/// Offset of the first byte of the first invalid UTF-8 sequence, if any.
pub fn invalid_utf8_offset(data: &[u8]) -> Option<usize> {
    match std::str::from_utf8(data) {
        Ok(_) => None,
        Err(e) => Some(e.valid_up_to()),
    }
}

/// Split at LF; strip one CR before each LF; a final line without LF counts.
/// Each span excludes the LF and a CR right before it.
pub fn split_lines(text: &str) -> Vec<Span> {
    let mut next = 0;
    let line = |line: &str| {
        let start = next;
        next += line.len();
        let line = line.strip_suffix("\r\n").or(line.strip_suffix('\n')).unwrap_or(line);
        Span::new(start, start + line.len())
    };
    text.split_inclusive('\n').map(line).collect()
}

#[inline]
pub fn is_ws(b: u8) -> bool {
    b == b' ' || b == b'\t'
}

/// Remove leading and trailing spaces and tabs.
pub fn trim_span(data: &[u8], s: Span) -> Span {
    let mut a = s.start;
    let mut b = s.end;
    while a < b && is_ws(data[a]) {
        a += 1;
    }
    while b > a && is_ws(data[b - 1]) {
        b -= 1;
    }
    Span::new(a, b)
}

pub fn is_blank(data: &[u8], s: Span) -> bool {
    s.of(data).iter().all(|&b| is_ws(b))
}

/// Remove trailing spaces and tabs.
pub fn trim_end(t: &[u8]) -> &[u8] {
    let mut b = t.len();
    while b > 0 && is_ws(t[b - 1]) {
        b -= 1;
    }
    &t[..b]
}

/// Number of leading spaces (0x20).
pub fn indent_of(t: &[u8]) -> usize {
    t.iter().take_while(|&&b| b == b' ').count()
}

/// Bytes allowed in page path segments and template names: `[a-z0-9_-]`.
pub fn is_name_byte(b: u8) -> bool {
    b.is_ascii_lowercase() || b.is_ascii_digit() || b == b'_' || b == b'-'
}

pub fn is_name(s: &[u8]) -> bool {
    !s.is_empty() && s.iter().all(|&b| is_name_byte(b))
}

/// Append the decimal form of `n`.
pub fn push_int(out: &mut Vec<u8>, n: i64) {
    if n < 0 {
        out.push(b'-');
    }
    let mut v = n.unsigned_abs();
    let mut buf = [0u8; 20];
    let mut i = buf.len();
    loop {
        i -= 1;
        buf[i] = b'0' + (v % 10) as u8;
        v /= 10;
        if v == 0 {
            break;
        }
    }
    out.extend_from_slice(&buf[i..]);
}

pub const FNV_OFFSET: u64 = 0xcbf2_9ce4_8422_2325;
pub const FNV_PRIME: u64 = 0x0100_0000_01b3;

/// FNV-1a 64 of `data` continuing from state `h` (start with [`FNV_OFFSET`]).
pub fn fnv1a64_from(mut h: u64, data: &[u8]) -> u64 {
    for &b in data {
        h = (h ^ b as u64).wrapping_mul(FNV_PRIME);
    }
    h
}

/// FNV-1a 64 of `data` (change detection, output and cache checksums).
pub fn fnv1a64(data: &[u8]) -> u64 {
    fnv1a64_from(FNV_OFFSET, data)
}

/// FNV-1a, for hash maps keyed by short byte strings (terms, slugs, page
/// paths). The std default (SipHash) is DoS-resistant but slow here.
#[derive(Clone, Copy, Debug)]
pub struct Fnv(u64);

impl Default for Fnv {
    fn default() -> Fnv {
        Fnv(FNV_OFFSET)
    }
}

impl std::hash::Hasher for Fnv {
    fn finish(&self) -> u64 {
        self.0
    }
    fn write(&mut self, bytes: &[u8]) {
        self.0 = fnv1a64_from(self.0, bytes);
    }
    /// A slice hashes its length too, for which one step is enough.
    fn write_usize(&mut self, n: usize) {
        self.0 = (self.0 ^ n as u64).wrapping_mul(FNV_PRIME);
    }
}

pub type FnvBuild = std::hash::BuildHasherDefault<Fnv>;
pub type FnvMap<K, V> = std::collections::HashMap<K, V, FnvBuild>;
pub type FnvSet<K> = std::collections::HashSet<K, FnvBuild>;

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn lines_crlf_and_final() {
        let lines = |d: &'static str| split_lines(d).iter().map(|l| &d[l.start..l.end]).collect::<Vec<_>>();
        assert_eq!(lines("a\r\nb\rc\n\nd"), ["a", "b\rc", "", "d"]);
        assert_eq!(lines("\r\r\n\r"), ["\r", "\r"]);
    }

    #[test]
    fn fnv_vectors() {
        assert_eq!(fnv1a64(b""), 0xcbf29ce484222325);
        assert_eq!(fnv1a64(b"a"), 0xaf63dc4c8601ec8c);
        assert_eq!(fnv1a64(b"foobar"), 0x85944171f73967e8);
    }

    #[test]
    fn ints() {
        let mut v = Vec::new();
        for n in [0i64, 7, -7, 1000000, -1000000, i64::MIN] {
            v.clear();
            push_int(&mut v, n);
            assert_eq!(v, n.to_string().into_bytes());
        }
    }

    #[test]
    fn utf8_offsets() {
        assert_eq!(invalid_utf8_offset("café".as_bytes()), None);
        assert_eq!(invalid_utf8_offset(b"ab\xc0\xafz"), Some(2));
        assert_eq!(invalid_utf8_offset(b"x\xed\xa0\x80"), Some(1));
    }
}
