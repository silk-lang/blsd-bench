//! Checksums and hash functions, implemented here (no library crypto):
//! the POSIX cksum CRC, CRC-32 (zlib), the BSD and System V sums, MD5,
//! SHA-1, SHA-256, SHA-512 and BLAKE2b-512.

// ---------------------------------------------------------------- CRCs

const fn crc_table(poly: u32, reflected: bool) -> [u32; 256] {
    let mut t = [0u32; 256];
    let mut i = 0;
    while i < 256 {
        let mut c = if reflected { i as u32 } else { (i as u32) << 24 };
        let mut k = 0;
        while k < 8 {
            c = if reflected {
                if c & 1 != 0 { (c >> 1) ^ poly } else { c >> 1 }
            } else if c & 0x8000_0000 != 0 {
                (c << 1) ^ poly
            } else {
                c << 1
            };
            k += 1;
        }
        t[i] = c;
        i += 1;
    }
    t
}

static CKSUM_TABLE: [u32; 256] = crc_table(0x04C1_1DB7, false);
static CRC32_TABLE: [u32; 256] = crc_table(0xEDB8_8320, true);

/// Incremental POSIX cksum over a byte stream.
#[derive(Default)]
pub struct Cksum {
    crc: u32,
    len: u64,
}

impl Cksum {
    fn step(crc: u32, b: u8) -> u32 {
        (crc << 8) ^ CKSUM_TABLE[usize::from((crc >> 24) as u8 ^ b)]
    }

    pub fn update(&mut self, data: &[u8]) {
        self.crc = data.iter().fold(self.crc, |c, &b| Self::step(c, b));
        self.len += data.len() as u64;
    }

    /// Bytes seen so far.
    pub fn size(&self) -> u64 {
        self.len
    }

    /// The checksum: the length appended least significant byte first,
    /// then complemented.
    pub fn crc(&self) -> u32 {
        let (mut crc, mut n) = (self.crc, self.len);
        while n > 0 {
            crc = Self::step(crc, n as u8);
            n >>= 8;
        }
        !crc
    }
}

/// CRC-32 as in zlib and gzip: reflected 0xEDB88320, initial and final
/// XOR 0xFFFFFFFF.
pub struct Crc32(u32);

impl Default for Crc32 {
    fn default() -> Self {
        Crc32(0xFFFF_FFFF)
    }
}

impl Crc32 {
    pub fn update(&mut self, data: &[u8]) {
        self.0 = data.iter().fold(self.0, |c, &b| (c >> 8) ^ CRC32_TABLE[usize::from(c as u8 ^ b)]);
    }

    pub fn value(&self) -> u32 {
        !self.0
    }
}

/// CRC-32 of a whole buffer.
pub fn crc32(data: &[u8]) -> u32 {
    let mut c = Crc32::default();
    c.update(data);
    c.value()
}

/// The BSD checksum (`sum -r`): rotate right, add, 16 bits.
#[derive(Default)]
pub struct BsdSum {
    sum: u16,
    len: u64,
}

impl BsdSum {
    pub fn update(&mut self, data: &[u8]) {
        for &b in data {
            self.sum = self.sum.rotate_right(1).wrapping_add(u16::from(b));
        }
        self.len += data.len() as u64;
    }

    pub fn value(&self) -> u16 {
        self.sum
    }

    pub fn size(&self) -> u64 {
        self.len
    }
}

/// The System V checksum (`sum -s`): the byte sum folded to 16 bits.
#[derive(Default)]
pub struct SysvSum {
    sum: u32,
    len: u64,
}

impl SysvSum {
    pub fn update(&mut self, data: &[u8]) {
        self.sum = data.iter().fold(self.sum, |s, &b| s.wrapping_add(u32::from(b)));
        self.len += data.len() as u64;
    }

    pub fn value(&self) -> u32 {
        let r = (self.sum & 0xffff) + (self.sum >> 16);
        (r & 0xffff) + (r >> 16)
    }

    pub fn size(&self) -> u64 {
        self.len
    }
}

// ---------------------------------------------------------------- hashes

/// A hash function over a byte stream.
pub trait Hash {
    /// Digest length in bytes.
    const SIZE: usize;
    fn update(&mut self, data: &[u8]);
    fn finish(self) -> Vec<u8>;
}

/// Collects input into N-byte blocks for a compression function.
struct Blocks<const N: usize> {
    buf: [u8; N],
    len: usize,
    total: u128,
}

impl<const N: usize> Default for Blocks<N> {
    fn default() -> Self {
        Blocks { buf: [0; N], len: 0, total: 0 }
    }
}

impl<const N: usize> Blocks<N> {
    fn feed(&mut self, mut data: &[u8], mut compress: impl FnMut(&[u8; N])) {
        self.total += data.len() as u128;
        if self.len > 0 {
            let k = (N - self.len).min(data.len());
            self.buf[self.len..self.len + k].copy_from_slice(&data[..k]);
            self.len += k;
            data = &data[k..];
            if self.len < N {
                return;
            }
            compress(&self.buf);
            self.len = 0;
        }
        let mut chunks = data.chunks_exact(N);
        for block in &mut chunks {
            compress(block.try_into().expect("N bytes"));
        }
        let rest = chunks.remainder();
        self.buf[..rest.len()].copy_from_slice(rest);
        self.len = rest.len();
    }

    /// Merkle–Damgård padding: 0x80, zeros, then the bit length in
    /// `len_bytes` bytes (big- or little-endian).
    fn pad(&mut self, len_bytes: usize, big_endian: bool, mut compress: impl FnMut(&[u8; N])) {
        let bits = self.total.wrapping_mul(8);
        let mut tail = vec![0x80u8];
        tail.resize((N + N - len_bytes - 1 - self.len) % N + 1, 0);
        let le = bits.to_le_bytes();
        if big_endian {
            tail.extend(le[..len_bytes].iter().rev());
        } else {
            tail.extend_from_slice(&le[..len_bytes]);
        }
        let total = self.total;
        self.feed(&tail, &mut compress);
        self.total = total;
        debug_assert_eq!(self.len, 0);
    }
}

// MD5 (RFC 1321)

pub struct Md5 {
    state: [u32; 4],
    blocks: Blocks<64>,
}

impl Default for Md5 {
    fn default() -> Self {
        Md5 { state: [0x6745_2301, 0xefcd_ab89, 0x98ba_dcfe, 0x1032_5476], blocks: Blocks::default() }
    }
}

const MD5_S: [u32; 64] = [
    7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 4,
    11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21,
];

const MD5_K: [u32; 64] = [
    0xd76aa478, 0xe8c7b756, 0x242070db, 0xc1bdceee, 0xf57c0faf, 0x4787c62a, 0xa8304613, 0xfd469501, 0x698098d8,
    0x8b44f7af, 0xffff5bb1, 0x895cd7be, 0x6b901122, 0xfd987193, 0xa679438e, 0x49b40821, 0xf61e2562, 0xc040b340,
    0x265e5a51, 0xe9b6c7aa, 0xd62f105d, 0x02441453, 0xd8a1e681, 0xe7d3fbc8, 0x21e1cde6, 0xc33707d6, 0xf4d50d87,
    0x455a14ed, 0xa9e3e905, 0xfcefa3f8, 0x676f02d9, 0x8d2a4c8a, 0xfffa3942, 0x8771f681, 0x6d9d6122, 0xfde5380c,
    0xa4beea44, 0x4bdecfa9, 0xf6bb4b60, 0xbebfbc70, 0x289b7ec6, 0xeaa127fa, 0xd4ef3085, 0x04881d05, 0xd9d4d039,
    0xe6db99e5, 0x1fa27cf8, 0xc4ac5665, 0xf4292244, 0x432aff97, 0xab9423a7, 0xfc93a039, 0x655b59c3, 0x8f0ccc92,
    0xffeff47d, 0x85845dd1, 0x6fa87e4f, 0xfe2ce6e0, 0xa3014314, 0x4e0811a1, 0xf7537e82, 0xbd3af235, 0x2ad7d2bb,
    0xeb86d391,
];

fn md5_compress(state: &mut [u32; 4], block: &[u8; 64]) {
    let m: [u32; 16] = std::array::from_fn(|i| u32::from_le_bytes(block[4 * i..4 * i + 4].try_into().expect("4")));
    let [mut a, mut b, mut c, mut d] = *state;
    for i in 0..64 {
        let (f, g) = match i / 16 {
            0 => ((b & c) | (!b & d), i),
            1 => ((d & b) | (!d & c), (5 * i + 1) % 16),
            2 => (b ^ c ^ d, (3 * i + 5) % 16),
            _ => (c ^ (b | !d), (7 * i) % 16),
        };
        let f = f.wrapping_add(a).wrapping_add(MD5_K[i]).wrapping_add(m[g]);
        (a, d, c) = (d, c, b);
        b = b.wrapping_add(f.rotate_left(MD5_S[i]));
    }
    for (s, v) in state.iter_mut().zip([a, b, c, d]) {
        *s = s.wrapping_add(v);
    }
}

impl Hash for Md5 {
    const SIZE: usize = 16;

    fn update(&mut self, data: &[u8]) {
        let state = &mut self.state;
        self.blocks.feed(data, |b| md5_compress(state, b));
    }

    fn finish(mut self) -> Vec<u8> {
        let state = &mut self.state;
        self.blocks.pad(8, false, |b| md5_compress(state, b));
        self.state.iter().flat_map(|w| w.to_le_bytes()).collect()
    }
}

// SHA-1 (FIPS 180-4)

pub struct Sha1 {
    state: [u32; 5],
    blocks: Blocks<64>,
}

impl Default for Sha1 {
    fn default() -> Self {
        Sha1 { state: [0x6745_2301, 0xEFCD_AB89, 0x98BA_DCFE, 0x1032_5476, 0xC3D2_E1F0], blocks: Blocks::default() }
    }
}

fn sha1_compress(state: &mut [u32; 5], block: &[u8; 64]) {
    let mut w = [0u32; 80];
    for i in 0..16 {
        w[i] = u32::from_be_bytes(block[4 * i..4 * i + 4].try_into().expect("4"));
    }
    for i in 16..80 {
        w[i] = (w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16]).rotate_left(1);
    }
    let [mut a, mut b, mut c, mut d, mut e] = *state;
    for (i, &wi) in w.iter().enumerate() {
        let (f, k) = match i / 20 {
            0 => ((b & c) | (!b & d), 0x5A82_7999),
            1 => (b ^ c ^ d, 0x6ED9_EBA1),
            2 => ((b & c) | (b & d) | (c & d), 0x8F1B_BCDC),
            _ => (b ^ c ^ d, 0xCA62_C1D6),
        };
        let t = a.rotate_left(5).wrapping_add(f).wrapping_add(e).wrapping_add(k).wrapping_add(wi);
        (e, d, c, b, a) = (d, c, b.rotate_left(30), a, t);
    }
    for (s, v) in state.iter_mut().zip([a, b, c, d, e]) {
        *s = s.wrapping_add(v);
    }
}

impl Hash for Sha1 {
    const SIZE: usize = 20;

    fn update(&mut self, data: &[u8]) {
        let state = &mut self.state;
        self.blocks.feed(data, |b| sha1_compress(state, b));
    }

    fn finish(mut self) -> Vec<u8> {
        let state = &mut self.state;
        self.blocks.pad(8, true, |b| sha1_compress(state, b));
        self.state.iter().flat_map(|w| w.to_be_bytes()).collect()
    }
}

// SHA-256 (FIPS 180-4)

pub struct Sha256 {
    state: [u32; 8],
    blocks: Blocks<64>,
}

impl Default for Sha256 {
    fn default() -> Self {
        Sha256 {
            state: [0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19],
            blocks: Blocks::default(),
        }
    }
}

const SHA256_K: [u32; 64] = [
    0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5, 0xd807aa98,
    0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174, 0xe49b69c1, 0xefbe4786,
    0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da, 0x983e5152, 0xa831c66d, 0xb00327c8,
    0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967, 0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13,
    0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85, 0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819,
    0xd6990624, 0xf40e3585, 0x106aa070, 0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a,
    0x5b9cca4f, 0x682e6ff3, 0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7,
    0xc67178f2,
];

fn sha256_compress(state: &mut [u32; 8], block: &[u8; 64]) {
    let mut w = [0u32; 64];
    for i in 0..16 {
        w[i] = u32::from_be_bytes(block[4 * i..4 * i + 4].try_into().expect("4"));
    }
    for i in 16..64 {
        let s0 = w[i - 15].rotate_right(7) ^ w[i - 15].rotate_right(18) ^ (w[i - 15] >> 3);
        let s1 = w[i - 2].rotate_right(17) ^ w[i - 2].rotate_right(19) ^ (w[i - 2] >> 10);
        w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
    }
    let mut v = *state;
    for i in 0..64 {
        let [a, b, c, d, e, f, g, h] = v;
        let s1 = e.rotate_right(6) ^ e.rotate_right(11) ^ e.rotate_right(25);
        let ch = (e & f) ^ (!e & g);
        let t1 = h.wrapping_add(s1).wrapping_add(ch).wrapping_add(SHA256_K[i]).wrapping_add(w[i]);
        let s0 = a.rotate_right(2) ^ a.rotate_right(13) ^ a.rotate_right(22);
        let maj = (a & b) ^ (a & c) ^ (b & c);
        v = [t1.wrapping_add(s0).wrapping_add(maj), a, b, c, d.wrapping_add(t1), e, f, g];
    }
    for (s, x) in state.iter_mut().zip(v) {
        *s = s.wrapping_add(x);
    }
}

impl Hash for Sha256 {
    const SIZE: usize = 32;

    fn update(&mut self, data: &[u8]) {
        let state = &mut self.state;
        self.blocks.feed(data, |b| sha256_compress(state, b));
    }

    fn finish(mut self) -> Vec<u8> {
        let state = &mut self.state;
        self.blocks.pad(8, true, |b| sha256_compress(state, b));
        self.state.iter().flat_map(|w| w.to_be_bytes()).collect()
    }
}

// SHA-512 (FIPS 180-4)

pub struct Sha512 {
    state: [u64; 8],
    blocks: Blocks<128>,
}

impl Default for Sha512 {
    fn default() -> Self {
        Sha512 { state: SHA512_IV, blocks: Blocks::default() }
    }
}

const SHA512_IV: [u64; 8] = [
    0x6a09e667f3bcc908,
    0xbb67ae8584caa73b,
    0x3c6ef372fe94f82b,
    0xa54ff53a5f1d36f1,
    0x510e527fade682d1,
    0x9b05688c2b3e6c1f,
    0x1f83d9abfb41bd6b,
    0x5be0cd19137e2179,
];

const SHA512_K: [u64; 80] = [
    0x428a2f98d728ae22, 0x7137449123ef65cd, 0xb5c0fbcfec4d3b2f, 0xe9b5dba58189dbbc, 0x3956c25bf348b538,
    0x59f111f1b605d019, 0x923f82a4af194f9b, 0xab1c5ed5da6d8118, 0xd807aa98a3030242, 0x12835b0145706fbe,
    0x243185be4ee4b28c, 0x550c7dc3d5ffb4e2, 0x72be5d74f27b896f, 0x80deb1fe3b1696b1, 0x9bdc06a725c71235,
    0xc19bf174cf692694, 0xe49b69c19ef14ad2, 0xefbe4786384f25e3, 0x0fc19dc68b8cd5b5, 0x240ca1cc77ac9c65,
    0x2de92c6f592b0275, 0x4a7484aa6ea6e483, 0x5cb0a9dcbd41fbd4, 0x76f988da831153b5, 0x983e5152ee66dfab,
    0xa831c66d2db43210, 0xb00327c898fb213f, 0xbf597fc7beef0ee4, 0xc6e00bf33da88fc2, 0xd5a79147930aa725,
    0x06ca6351e003826f, 0x142929670a0e6e70, 0x27b70a8546d22ffc, 0x2e1b21385c26c926, 0x4d2c6dfc5ac42aed,
    0x53380d139d95b3df, 0x650a73548baf63de, 0x766a0abb3c77b2a8, 0x81c2c92e47edaee6, 0x92722c851482353b,
    0xa2bfe8a14cf10364, 0xa81a664bbc423001, 0xc24b8b70d0f89791, 0xc76c51a30654be30, 0xd192e819d6ef5218,
    0xd69906245565a910, 0xf40e35855771202a, 0x106aa07032bbd1b8, 0x19a4c116b8d2d0c8, 0x1e376c085141ab53,
    0x2748774cdf8eeb99, 0x34b0bcb5e19b48a8, 0x391c0cb3c5c95a63, 0x4ed8aa4ae3418acb, 0x5b9cca4f7763e373,
    0x682e6ff3d6b2b8a3, 0x748f82ee5defb2fc, 0x78a5636f43172f60, 0x84c87814a1f0ab72, 0x8cc702081a6439ec,
    0x90befffa23631e28, 0xa4506cebde82bde9, 0xbef9a3f7b2c67915, 0xc67178f2e372532b, 0xca273eceea26619c,
    0xd186b8c721c0c207, 0xeada7dd6cde0eb1e, 0xf57d4f7fee6ed178, 0x06f067aa72176fba, 0x0a637dc5a2c898a6,
    0x113f9804bef90dae, 0x1b710b35131c471b, 0x28db77f523047d84, 0x32caab7b40c72493, 0x3c9ebe0a15c9bebc,
    0x431d67c49c100d4c, 0x4cc5d4becb3e42b6, 0x597f299cfc657e2a, 0x5fcb6fab3ad6faec, 0x6c44198c4a475817,
];

fn sha512_compress(state: &mut [u64; 8], block: &[u8; 128]) {
    let mut w = [0u64; 80];
    for i in 0..16 {
        w[i] = u64::from_be_bytes(block[8 * i..8 * i + 8].try_into().expect("8"));
    }
    for i in 16..80 {
        let s0 = w[i - 15].rotate_right(1) ^ w[i - 15].rotate_right(8) ^ (w[i - 15] >> 7);
        let s1 = w[i - 2].rotate_right(19) ^ w[i - 2].rotate_right(61) ^ (w[i - 2] >> 6);
        w[i] = w[i - 16].wrapping_add(s0).wrapping_add(w[i - 7]).wrapping_add(s1);
    }
    let mut v = *state;
    for i in 0..80 {
        let [a, b, c, d, e, f, g, h] = v;
        let s1 = e.rotate_right(14) ^ e.rotate_right(18) ^ e.rotate_right(41);
        let ch = (e & f) ^ (!e & g);
        let t1 = h.wrapping_add(s1).wrapping_add(ch).wrapping_add(SHA512_K[i]).wrapping_add(w[i]);
        let s0 = a.rotate_right(28) ^ a.rotate_right(34) ^ a.rotate_right(39);
        let maj = (a & b) ^ (a & c) ^ (b & c);
        v = [t1.wrapping_add(s0).wrapping_add(maj), a, b, c, d.wrapping_add(t1), e, f, g];
    }
    for (s, x) in state.iter_mut().zip(v) {
        *s = s.wrapping_add(x);
    }
}

impl Hash for Sha512 {
    const SIZE: usize = 64;

    fn update(&mut self, data: &[u8]) {
        let state = &mut self.state;
        self.blocks.feed(data, |b| sha512_compress(state, b));
    }

    fn finish(mut self) -> Vec<u8> {
        let state = &mut self.state;
        self.blocks.pad(16, true, |b| sha512_compress(state, b));
        self.state.iter().flat_map(|w| w.to_be_bytes()).collect()
    }
}

// BLAKE2b-512, unkeyed (RFC 7693)

pub struct Blake2b {
    h: [u64; 8],
    buf: [u8; 128],
    len: usize,
    total: u128,
}

const BLAKE2B_SIGMA: [[usize; 16]; 10] = [
    [0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15],
    [14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3],
    [11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4],
    [7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8],
    [9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13],
    [2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9],
    [12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11],
    [13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10],
    [6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5],
    [10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0],
];

impl Default for Blake2b {
    fn default() -> Self {
        let mut h = SHA512_IV;
        h[0] ^= 0x0101_0000 ^ 64;
        Blake2b { h, buf: [0; 128], len: 0, total: 0 }
    }
}

impl Blake2b {
    fn compress(&mut self, last: bool) {
        let m: [u64; 16] = std::array::from_fn(|i| u64::from_le_bytes(self.buf[8 * i..8 * i + 8].try_into().expect("8")));
        let mut v = [0u64; 16];
        v[..8].copy_from_slice(&self.h);
        v[8..].copy_from_slice(&SHA512_IV);
        v[12] ^= self.total as u64;
        v[13] ^= (self.total >> 64) as u64;
        if last {
            v[14] = !v[14];
        }
        let mut g = |a: usize, b: usize, c: usize, d: usize, x: u64, y: u64| {
            v[a] = v[a].wrapping_add(v[b]).wrapping_add(x);
            v[d] = (v[d] ^ v[a]).rotate_right(32);
            v[c] = v[c].wrapping_add(v[d]);
            v[b] = (v[b] ^ v[c]).rotate_right(24);
            v[a] = v[a].wrapping_add(v[b]).wrapping_add(y);
            v[d] = (v[d] ^ v[a]).rotate_right(16);
            v[c] = v[c].wrapping_add(v[d]);
            v[b] = (v[b] ^ v[c]).rotate_right(63);
        };
        for round in 0..12 {
            let s = &BLAKE2B_SIGMA[round % 10];
            g(0, 4, 8, 12, m[s[0]], m[s[1]]);
            g(1, 5, 9, 13, m[s[2]], m[s[3]]);
            g(2, 6, 10, 14, m[s[4]], m[s[5]]);
            g(3, 7, 11, 15, m[s[6]], m[s[7]]);
            g(0, 5, 10, 15, m[s[8]], m[s[9]]);
            g(1, 6, 11, 12, m[s[10]], m[s[11]]);
            g(2, 7, 8, 13, m[s[12]], m[s[13]]);
            g(3, 4, 9, 14, m[s[14]], m[s[15]]);
        }
        for i in 0..8 {
            self.h[i] ^= v[i] ^ v[i + 8];
        }
    }
}

impl Hash for Blake2b {
    const SIZE: usize = 64;

    fn update(&mut self, mut data: &[u8]) {
        // The final block is compressed by finish, so a full buffer waits
        // until more data arrives.
        while !data.is_empty() {
            if self.len == 128 {
                self.total += 128;
                self.compress(false);
                self.len = 0;
            }
            let k = (128 - self.len).min(data.len());
            self.buf[self.len..self.len + k].copy_from_slice(&data[..k]);
            self.len += k;
            data = &data[k..];
        }
    }

    fn finish(mut self) -> Vec<u8> {
        self.total += self.len as u128;
        self.buf[self.len..].fill(0);
        self.compress(true);
        self.h.iter().flat_map(|w| w.to_le_bytes()).collect()
    }
}

/// The digest of a whole buffer.
pub fn digest<H: Hash + Default>(data: &[u8]) -> Vec<u8> {
    let mut h = H::default();
    h.update(data);
    h.finish()
}

// ---------------------------------------------------------------- the digest commands

/// What the md5sum-style driver needs from its command: whole-file reads
/// (reporting `NAME: REASON` on failure), stdout and diagnostics.
pub trait SumIo {
    fn read(&mut self, name: &[u8]) -> Option<Vec<u8>>;
    fn out(&mut self, bytes: &[u8]);
    /// Prints "toolb: CMD: " + text.
    fn diag(&mut self, text: &[u8]);
}

fn hex(bytes: &[u8]) -> Vec<u8> {
    const DIGITS: &[u8; 16] = b"0123456789abcdef";
    bytes.iter().flat_map(|&b| [DIGITS[usize::from(b >> 4)], DIGITS[usize::from(b & 15)]]).collect()
}

/// Line prefix and printed form of a name (spec/full.md 4).
fn shown_name(name: &[u8]) -> (&'static [u8], Vec<u8>) {
    if !name.contains(&b'\\') && !name.contains(&b'\n') {
        return (b"", name.to_vec());
    }
    let mut out = Vec::with_capacity(name.len() + 2);
    for &b in name {
        match b {
            b'\\' => out.extend_from_slice(b"\\\\"),
            b'\n' => out.extend_from_slice(b"\\n"),
            _ => out.push(b),
        }
    }
    (b"\\", out)
}

fn unescape(s: &[u8]) -> Option<Vec<u8>> {
    let mut out = Vec::with_capacity(s.len());
    let mut i = 0;
    while i < s.len() {
        if s[i] == b'\\' {
            out.push(match s.get(i + 1) {
                Some(b'\\') => b'\\',
                Some(b'n') => b'\n',
                _ => return None,
            });
            i += 2;
        } else {
            out.push(s[i]);
            i += 1;
        }
    }
    Some(out)
}

/// A well-formed check line: (lowercase hex, name).
fn parse_check_line(line: &[u8], hexlen: usize) -> Option<(Vec<u8>, Vec<u8>)> {
    let (esc, s) = match line.strip_prefix(b"\\") {
        Some(rest) => (true, rest),
        None => (false, line),
    };
    if s.len() < hexlen + 3 {
        return None;
    }
    let (hx, sep, name) = (&s[..hexlen], &s[hexlen..hexlen + 2], &s[hexlen + 2..]);
    if !hx.iter().all(u8::is_ascii_hexdigit) || (sep != b"  " && sep != b" *") {
        return None;
    }
    let name = if esc { unescape(name).filter(|n| !n.is_empty())? } else { name.to_vec() };
    Some((hx.to_ascii_lowercase(), name))
}

fn count(n: usize, one: &str, many: &str) -> Vec<u8> {
    format!("{n} {}", if n == 1 { one } else { many }).into_bytes()
}

/// md5sum and friends (spec/full.md 4) for hash H over the operands; the
/// exit status.
pub fn sum_command<H: Hash + Default>(check: bool, ops: &[Vec<u8>], io: &mut impl SumIo) -> i32 {
    let dash = [b"-".to_vec()];
    let ops = if ops.is_empty() { &dash[..] } else { ops };
    let mut status = 0;
    if !check {
        for op in ops {
            let Some(data) = io.read(op) else {
                status = 2;
                continue;
            };
            let (pre, shown) = shown_name(op);
            io.out(&[pre, &hex(&digest::<H>(&data)), b"  ", &shown, b"\n"].concat());
        }
        return status;
    }
    for op in ops {
        let Some(text) = io.read(op) else {
            status = 2;
            continue;
        };
        let (mut bad, mut unread, mut mismatched, mut good) = (0, 0, 0, 0);
        let mut lines: Vec<&[u8]> = text.split_inclusive(|&b| b == b'\n').collect();
        for line in lines.iter_mut() {
            *line = line.strip_suffix(b"\n").unwrap_or(line);
        }
        for line in lines {
            let Some((want, name)) = parse_check_line(line, 2 * H::SIZE) else {
                bad += 1;
                continue;
            };
            good += 1;
            let (pre, shown) = shown_name(&name);
            match io.read(&name) {
                None => {
                    io.out(&[pre, &shown, b": FAILED open or read\n"].concat());
                    unread += 1;
                }
                Some(data) if hex(&digest::<H>(&data)) == want => io.out(&[pre, &shown, b": OK\n"].concat()),
                Some(_) => {
                    io.out(&[pre, &shown, b": FAILED\n"].concat());
                    mismatched += 1;
                }
            }
        }
        if good == 0 {
            io.diag(&[op, &b": no properly formatted checksum lines found"[..]].concat());
            status = status.max(1);
            continue;
        }
        if bad > 0 {
            io.diag(&[&b"WARNING: "[..], &count(bad, "line is", "lines are"), b" improperly formatted"].concat());
        }
        if unread > 0 {
            io.diag(&[&b"WARNING: "[..], &count(unread, "listed file", "listed files"), b" could not be read"].concat());
        }
        if mismatched > 0 {
            io.diag(
                &[&b"WARNING: "[..], &count(mismatched, "computed checksum", "computed checksums"), b" did NOT match"]
                    .concat(),
            );
        }
        if unread > 0 || mismatched > 0 {
            status = status.max(1);
        }
    }
    status
}
