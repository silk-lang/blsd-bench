//! DEFLATE (RFC 1951), implemented here: an inflater for stored, fixed and
//! dynamic blocks, and the exact fixed-Huffman LZ77 compressor of
//! spec/full.md (gzip); plus gzip (RFC 1952) member framing.

/// Base lengths and extra bits of length codes 257..285.
const LEN_BASE: [u16; 29] = [3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258];
const LEN_EXTRA: [u8; 29] = [0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0];
/// Base distances and extra bits of distance codes 0..29.
const DIST_BASE: [u16; 30] = [
    1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193,
    12289, 16385, 24577,
];
const DIST_EXTRA: [u8; 30] = [0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13];
/// Order of code length code lengths in a dynamic block header.
const CL_ORDER: [usize; 19] = [16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15];

/// Malformed compressed data.
#[derive(Debug)]
pub struct Invalid;

struct BitReader<'a> {
    data: &'a [u8],
    pos: usize,
    bit: u32,
    nbits: u32,
}

impl BitReader<'_> {
    fn bits(&mut self, n: u32) -> Result<u32, Invalid> {
        while self.nbits < n {
            let b = *self.data.get(self.pos).ok_or(Invalid)?;
            self.pos += 1;
            self.bit |= u32::from(b) << self.nbits;
            self.nbits += 8;
        }
        let v = self.bit & ((1u32 << n) - 1);
        self.bit >>= n;
        self.nbits -= n;
        Ok(v)
    }

    /// Drops the bits left in the current byte.
    fn align(&mut self) {
        self.bit = 0;
        self.nbits = 0;
    }
}

/// A canonical Huffman code as counts per length and symbols by code.
struct Huffman {
    count: [u16; 16],
    symbol: Vec<u16>,
}

impl Huffman {
    /// Builds the code for `lengths`. Over-subscribed sets are invalid;
    /// as in zlib, an incomplete set is accepted only when its longest
    /// code has length 1 (`partial`), or when no symbol is coded at all.
    fn new(lengths: &[u8], partial: bool) -> Result<Self, Invalid> {
        let mut count = [0u16; 16];
        for &l in lengths {
            count[usize::from(l)] += 1;
        }
        count[0] = 0;
        let max = (1..16).rev().find(|&l| count[l] != 0).unwrap_or(0);
        let mut left: i32 = 1;
        for &c in &count[1..] {
            left = left * 2 - i32::from(c);
            if left < 0 {
                return Err(Invalid);
            }
        }
        if max != 0 && left > 0 && !(partial && max == 1) {
            return Err(Invalid);
        }
        let mut offs = [0u16; 16];
        for l in 1..15 {
            offs[l + 1] = offs[l] + count[l];
        }
        let mut symbol = vec![0u16; lengths.len()];
        for (s, &l) in lengths.iter().enumerate() {
            if l != 0 {
                symbol[usize::from(offs[usize::from(l)])] = s as u16;
                offs[usize::from(l)] += 1;
            }
        }
        Ok(Huffman { count, symbol })
    }

    fn decode(&self, r: &mut BitReader) -> Result<u16, Invalid> {
        let (mut code, mut first, mut index) = (0i32, 0i32, 0i32);
        for len in 1..16 {
            code |= r.bits(1)? as i32;
            let count = i32::from(self.count[len]);
            if code - count < first {
                return Ok(self.symbol[(index + (code - first)) as usize]);
            }
            index += count;
            first = (first + count) << 1;
            code <<= 1;
        }
        Err(Invalid)
    }
}

fn fixed_codes() -> (Huffman, Huffman) {
    let mut lit = [8u8; 288];
    lit[144..256].fill(9);
    lit[256..280].fill(7);
    (Huffman::new(&lit, false).expect("fixed"), Huffman::new(&[5u8; 32], false).expect("fixed"))
}

fn dynamic_codes(r: &mut BitReader) -> Result<(Huffman, Huffman), Invalid> {
    let nlen = r.bits(5)? as usize + 257;
    let ndist = r.bits(5)? as usize + 1;
    let ncode = r.bits(4)? as usize + 4;
    if nlen > 286 || ndist > 30 {
        return Err(Invalid);
    }
    let mut cl = [0u8; 19];
    for &i in &CL_ORDER[..ncode] {
        cl[i] = r.bits(3)? as u8;
    }
    let clcode = Huffman::new(&cl, false)?;
    let mut lengths = Vec::with_capacity(nlen + ndist);
    while lengths.len() < nlen + ndist {
        let sym = clcode.decode(r)?;
        let (value, repeat) = match sym {
            0..=15 => (sym as u8, 1),
            16 => (*lengths.last().ok_or(Invalid)?, 3 + r.bits(2)?),
            17 => (0, 3 + r.bits(3)?),
            _ => (0, 11 + r.bits(7)?),
        };
        if lengths.len() + repeat as usize > nlen + ndist {
            return Err(Invalid);
        }
        lengths.extend(std::iter::repeat_n(value, repeat as usize));
    }
    if lengths[256] == 0 {
        return Err(Invalid);
    }
    Ok((Huffman::new(&lengths[..nlen], true)?, Huffman::new(&lengths[nlen..], true)?))
}

/// Inflates a raw deflate stream; returns the data and the number of input
/// bytes used (the last partial byte included).
pub fn inflate(data: &[u8]) -> Result<(Vec<u8>, usize), Invalid> {
    let mut r = BitReader { data, pos: 0, bit: 0, nbits: 0 };
    let mut out = Vec::new();
    loop {
        let last = r.bits(1)? == 1;
        match r.bits(2)? {
            0 => {
                r.align();
                let header = data.get(r.pos..r.pos + 4).ok_or(Invalid)?;
                let len = usize::from(u16::from_le_bytes([header[0], header[1]]));
                if u16::from_le_bytes([header[2], header[3]]) != !(len as u16) {
                    return Err(Invalid);
                }
                r.pos += 4;
                out.extend_from_slice(data.get(r.pos..r.pos + len).ok_or(Invalid)?);
                r.pos += len;
            }
            kind @ (1 | 2) => {
                let (lit, dist) = if kind == 1 { fixed_codes() } else { dynamic_codes(&mut r)? };
                loop {
                    let sym = usize::from(lit.decode(&mut r)?);
                    if sym < 256 {
                        out.push(sym as u8);
                        continue;
                    }
                    if sym == 256 {
                        break;
                    }
                    let k = sym - 257;
                    if k >= 29 {
                        return Err(Invalid);
                    }
                    let len = usize::from(LEN_BASE[k]) + r.bits(u32::from(LEN_EXTRA[k]))? as usize;
                    let d = usize::from(dist.decode(&mut r)?);
                    if d >= 30 {
                        return Err(Invalid);
                    }
                    let back = usize::from(DIST_BASE[d]) + r.bits(u32::from(DIST_EXTRA[d]))? as usize;
                    if back > out.len() {
                        return Err(Invalid);
                    }
                    let start = out.len() - back;
                    for i in 0..len {
                        out.push(out[start + i]);
                    }
                }
            }
            _ => return Err(Invalid),
        }
        if last {
            return Ok((out, r.pos));
        }
    }
}

struct BitWriter {
    out: Vec<u8>,
    bit: u64,
    nbits: u32,
}

impl BitWriter {
    fn bits(&mut self, v: u32, n: u32) {
        self.bit |= u64::from(v) << self.nbits;
        self.nbits += n;
        while self.nbits >= 8 {
            self.out.push(self.bit as u8);
            self.bit >>= 8;
            self.nbits -= 8;
        }
    }

    /// A Huffman code, sent most significant bit first.
    fn code(&mut self, code: u32, len: u32) {
        self.bits(code.reverse_bits() >> (32 - len), len);
    }

    fn literal(&mut self, sym: u32) {
        match sym {
            0..=143 => self.code(0x30 + sym, 8),
            144..=255 => self.code(0x190 + sym - 144, 9),
            256..=279 => self.code(sym - 256, 7),
            _ => self.code(0xC0 + sym - 280, 8),
        }
    }

    fn finish(mut self) -> Vec<u8> {
        if self.nbits > 0 {
            self.out.push(self.bit as u8);
        }
        self.out
    }
}

const WINDOW: usize = 32768;
const MAX_MATCH: usize = 258;
const MAX_CHAIN: usize = 128;
const HASH_BITS: u32 = 16;

/// Compresses data as one final fixed-Huffman block using the LZ77 parse
/// of spec/full.md (gzip).
pub fn deflate_fixed(data: &[u8]) -> Vec<u8> {
    let n = data.len();
    let mut w = BitWriter { out: Vec::with_capacity(n / 2 + 16), bit: 0, nbits: 0 };
    w.bits(1, 1);
    w.bits(1, 2);
    let key = |p: usize| u32::from(data[p]) << 16 | u32::from(data[p + 1]) << 8 | u32::from(data[p + 2]);
    let hash = |k: u32| (k.wrapping_mul(0x9E37_79B1) >> (32 - HASH_BITS)) as usize;
    // Chains of earlier positions per hash bucket, most recent first.
    let mut head = vec![usize::MAX; 1 << HASH_BITS];
    let mut prev = vec![usize::MAX; n];
    let insert = |p: usize, head: &mut [usize], prev: &mut [usize]| {
        if p + 3 <= n {
            let h = hash(key(p));
            prev[p] = head[h];
            head[h] = p;
        }
    };
    let mut i = 0;
    while i < n {
        let (mut best_len, mut best_dist) = (0, 0);
        if n - i >= 3 {
            let k = key(i);
            let limit = MAX_MATCH.min(n - i);
            let mut j = head[hash(k)];
            let mut seen = 0;
            while j != usize::MAX && i - j <= WINDOW && seen < MAX_CHAIN {
                if key(j) == k {
                    seen += 1;
                    // Only a match that also has the next byte is longer.
                    if data[j + best_len] != data[i + best_len] {
                        j = prev[j];
                        continue;
                    }
                    let len = data[j..].iter().zip(&data[i..i + limit]).take_while(|(a, b)| a == b).count();
                    if len > best_len {
                        (best_len, best_dist) = (len, i - j);
                        if len == limit {
                            break;
                        }
                    }
                }
                j = prev[j];
            }
        }
        if best_len >= 3 {
            let k = LEN_BASE.iter().rposition(|&b| usize::from(b) <= best_len).expect("len >= 3");
            w.literal(257 + k as u32);
            w.bits((best_len - usize::from(LEN_BASE[k])) as u32, u32::from(LEN_EXTRA[k]));
            let d = DIST_BASE.iter().rposition(|&b| usize::from(b) <= best_dist).expect("dist >= 1");
            w.code(d as u32, 5);
            w.bits((best_dist - usize::from(DIST_BASE[d])) as u32, u32::from(DIST_EXTRA[d]));
            for p in i..i + best_len {
                insert(p, &mut head, &mut prev);
            }
            i += best_len;
        } else {
            w.literal(u32::from(data[i]));
            insert(i, &mut head, &mut prev);
            i += 1;
        }
    }
    w.literal(256);
    w.finish()
}

// ---------------------------------------------------------------- gzip

const FTEXT_MASK: u8 = 0xE0;
const FHCRC: u8 = 2;
const FEXTRA: u8 = 4;
const FNAME: u8 = 8;
const FCOMMENT: u8 = 16;

/// The gzip member spec/full.md prescribes: fixed header, one fixed
/// block, then `crc` (CRC-32 of data, computed by the caller) and length.
pub fn gzip_member(data: &[u8], crc: u32) -> Vec<u8> {
    let mut out = vec![0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff];
    out.extend(deflate_fixed(data));
    out.extend_from_slice(&crc.to_le_bytes());
    out.extend_from_slice(&(data.len() as u32).to_le_bytes());
    out
}

/// One decoded gzip member: its data and the CRC-32 and length stored in
/// its trailer (the caller verifies them).
pub struct Member {
    pub data: Vec<u8>,
    pub crc: u32,
    pub size: u32,
}

/// Splits a gzip stream into members, inflating each. Header flags are
/// honoured; anything that is not a sequence of members is Invalid.
pub fn gunzip_members(mut input: &[u8]) -> Result<Vec<Member>, Invalid> {
    let mut members = Vec::new();
    loop {
        let header = input.get(..10).ok_or(Invalid)?;
        if header[..3] != [0x1f, 0x8b, 8] || header[3] & FTEXT_MASK != 0 {
            return Err(Invalid);
        }
        let flags = header[3];
        let mut pos = 10;
        if flags & FEXTRA != 0 {
            let xlen = input.get(pos..pos + 2).ok_or(Invalid)?;
            pos += 2 + usize::from(u16::from_le_bytes([xlen[0], xlen[1]]));
        }
        for flag in [FNAME, FCOMMENT] {
            if flags & flag != 0 {
                pos += input.get(pos..).ok_or(Invalid)?.iter().position(|&b| b == 0).ok_or(Invalid)? + 1;
            }
        }
        if flags & FHCRC != 0 {
            pos += 2;
        }
        let (data, used) = inflate(input.get(pos..).ok_or(Invalid)?)?;
        pos += used;
        let trailer = input.get(pos..pos + 8).ok_or(Invalid)?;
        let word = |k: usize| u32::from_le_bytes(trailer[k..k + 4].try_into().expect("4"));
        members.push(Member { data, crc: word(0), size: word(4) });
        input = &input[pos + 8..];
        if input.is_empty() {
            return Ok(members);
        }
    }
}
