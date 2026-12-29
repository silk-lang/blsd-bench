//! Checksums and hash functions.
const std = @import("std");

/// POSIX cksum: CRC-32 with polynomial 0x04C11DB7, MSB first, the length
/// appended least significant byte first, result complemented.
pub const Cksum = struct {
    crc: u32 = 0,
    len: u64 = 0,

    const table = blk: {
        @setEvalBranchQuota(10000);
        var t: [256]u32 = undefined;
        for (&t, 0..) |*e, i| {
            var c: u32 = @as(u32, i) << 24;
            for (0..8) |_| c = if (c & 0x80000000 != 0) (c << 1) ^ 0x04C11DB7 else c << 1;
            e.* = c;
        }
        break :blk t;
    };

    fn step(crc: u32, b: u8) u32 {
        return (crc << 8) ^ table[(crc >> 24) ^ b];
    }

    pub fn update(self: *Cksum, bytes: []const u8) void {
        var crc = self.crc;
        for (bytes) |b| crc = step(crc, b);
        self.crc = crc;
        self.len += bytes.len;
    }

    pub fn final(self: *const Cksum) u32 {
        var crc = self.crc;
        var n = self.len;
        while (n != 0) : (n >>= 8) crc = step(crc, @truncate(n));
        return ~crc;
    }
};

/// CRC-32 as in zlib: reflected polynomial 0xEDB88320, initial and final XOR 0xFFFFFFFF.
pub const Crc32 = struct {
    state: u32 = 0xffffffff,

    const table = blk: {
        @setEvalBranchQuota(10000);
        var t: [256]u32 = undefined;
        for (&t, 0..) |*e, i| {
            var c: u32 = i;
            for (0..8) |_| c = if (c & 1 != 0) (c >> 1) ^ 0xEDB88320 else c >> 1;
            e.* = c;
        }
        break :blk t;
    };

    pub fn update(self: *Crc32, bytes: []const u8) void {
        var c = self.state;
        for (bytes) |b| c = table[(c ^ b) & 0xff] ^ (c >> 8);
        self.state = c;
    }

    pub fn final(self: *const Crc32) u32 {
        return ~self.state;
    }
};

pub fn crc32(bytes: []const u8) u32 {
    var c = Crc32{};
    c.update(bytes);
    return c.final();
}

/// BSD `sum -r` checksum (16-bit rotate-and-add).
pub const BsdSum = struct {
    c: u16 = 0,
    len: u64 = 0,

    pub fn update(self: *BsdSum, bytes: []const u8) void {
        var c: u32 = self.c;
        for (bytes) |b| {
            c = (c >> 1) + ((c & 1) << 15);
            c = (c + b) & 0xffff;
        }
        self.c = @intCast(c);
        self.len += bytes.len;
    }
};

/// System V `sum -s` checksum (byte sum folded to 16 bits).
pub const SysvSum = struct {
    s: u32 = 0,
    len: u64 = 0,

    pub fn update(self: *SysvSum, bytes: []const u8) void {
        var s = self.s;
        for (bytes) |b| s +%= b;
        self.s = s;
        self.len += bytes.len;
    }

    pub fn final(self: *const SysvSum) u32 {
        const r = (self.s & 0xffff) + (self.s >> 16);
        return (r & 0xffff) + (r >> 16);
    }
};

/// Buffers input into fixed-size blocks for a compression function.
fn BlockBuffer(comptime size: usize) type {
    return struct {
        buf: [size]u8 = undefined,
        len: usize = 0,
        total: u128 = 0,

        /// Feeds bytes; calls compress(ctx, block) for every full block.
        fn feed(self: *@This(), bytes: []const u8, ctx: anytype, comptime compress: anytype) void {
            var b = bytes;
            self.total += b.len;
            if (self.len > 0) {
                const k = @min(size - self.len, b.len);
                @memcpy(self.buf[self.len..][0..k], b[0..k]);
                self.len += k;
                b = b[k..];
                if (self.len < size) return;
                compress(ctx, &self.buf);
                self.len = 0;
            }
            while (b.len >= size) {
                compress(ctx, b[0..size]);
                b = b[size..];
            }
            @memcpy(self.buf[0..b.len], b);
            self.len = b.len;
        }
    };
}

/// Merkle–Damgård padding: 0x80, zeros, then the bit length in len_bytes bytes.
fn mdPad(comptime size: usize, comptime len_bytes: usize, big: bool, bb: anytype, ctx: anytype, comptime compress: anytype) void {
    const bits: u128 = bb.total * 8;
    var tail: [2 * size]u8 = @splat(0);
    @memcpy(tail[0..bb.len], bb.buf[0..bb.len]);
    tail[bb.len] = 0x80;
    const n: usize = if (bb.len + 1 + len_bytes <= size) size else 2 * size;
    for (0..len_bytes) |k| {
        const shift: u7 = @intCast(8 * k);
        const v: u8 = if (k < 16) @truncate(bits >> shift) else 0;
        if (big) tail[n - 1 - k] = v else tail[n - len_bytes + k] = v;
    }
    compress(ctx, tail[0..size]);
    if (n == 2 * size) compress(ctx, tail[size..][0..size]);
}

pub const Md5 = struct {
    pub const digest_len = 16;
    h: [4]u32 = .{ 0x67452301, 0xefcdab89, 0x98badcfe, 0x10325476 },
    bb: BlockBuffer(64) = .{},

    const s = [64]u5{ 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 7, 12, 17, 22, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 5, 9, 14, 20, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 4, 11, 16, 23, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21, 6, 10, 15, 21 };
    const k = blk: {
        @setEvalBranchQuota(100000);
        var t: [64]u32 = undefined;
        for (&t, 0..) |*e, i| e.* = @intFromFloat(@floor(@abs(@sin(@as(f64, @floatFromInt(i + 1)))) * 4294967296.0));
        break :blk t;
    };

    fn compress(self: *Md5, block: *const [64]u8) void {
        var m: [16]u32 = undefined;
        for (&m, 0..) |*w, i| w.* = std.mem.readInt(u32, block[4 * i ..][0..4], .little);
        var a = self.h[0];
        var b = self.h[1];
        var c = self.h[2];
        var d = self.h[3];
        for (0..64) |i| {
            var f: u32 = undefined;
            var g: usize = undefined;
            switch (i / 16) {
                0 => {
                    f = (b & c) | (~b & d);
                    g = i;
                },
                1 => {
                    f = (d & b) | (~d & c);
                    g = (5 * i + 1) % 16;
                },
                2 => {
                    f = b ^ c ^ d;
                    g = (3 * i + 5) % 16;
                },
                else => {
                    f = c ^ (b | ~d);
                    g = (7 * i) % 16;
                },
            }
            const t = d;
            d = c;
            c = b;
            b = b +% std.math.rotl(u32, a +% f +% k[i] +% m[g], s[i]);
            a = t;
        }
        self.h[0] +%= a;
        self.h[1] +%= b;
        self.h[2] +%= c;
        self.h[3] +%= d;
    }

    pub fn init() Md5 {
        return .{};
    }

    pub fn update(self: *Md5, bytes: []const u8) void {
        self.bb.feed(bytes, self, compress);
    }

    pub fn final(self: *Md5, out: *[digest_len]u8) void {
        mdPad(64, 8, false, &self.bb, self, compress);
        for (self.h, 0..) |v, i| std.mem.writeInt(u32, out[4 * i ..][0..4], v, .little);
    }
};

pub const Sha1 = struct {
    pub const digest_len = 20;
    h: [5]u32 = .{ 0x67452301, 0xEFCDAB89, 0x98BADCFE, 0x10325476, 0xC3D2E1F0 },
    bb: BlockBuffer(64) = .{},

    fn compress(self: *Sha1, block: *const [64]u8) void {
        var w: [80]u32 = undefined;
        for (0..16) |i| w[i] = std.mem.readInt(u32, block[4 * i ..][0..4], .big);
        for (16..80) |i| w[i] = std.math.rotl(u32, w[i - 3] ^ w[i - 8] ^ w[i - 14] ^ w[i - 16], 1);
        var a = self.h[0];
        var b = self.h[1];
        var c = self.h[2];
        var d = self.h[3];
        var e = self.h[4];
        for (0..80) |i| {
            const f: u32, const kk: u32 = switch (i / 20) {
                0 => .{ (b & c) | (~b & d), 0x5A827999 },
                1 => .{ b ^ c ^ d, 0x6ED9EBA1 },
                2 => .{ (b & c) | (b & d) | (c & d), 0x8F1BBCDC },
                else => .{ b ^ c ^ d, 0xCA62C1D6 },
            };
            const t = std.math.rotl(u32, a, 5) +% f +% e +% kk +% w[i];
            e = d;
            d = c;
            c = std.math.rotl(u32, b, 30);
            b = a;
            a = t;
        }
        self.h[0] +%= a;
        self.h[1] +%= b;
        self.h[2] +%= c;
        self.h[3] +%= d;
        self.h[4] +%= e;
    }

    pub fn init() Sha1 {
        return .{};
    }

    pub fn update(self: *Sha1, bytes: []const u8) void {
        self.bb.feed(bytes, self, compress);
    }

    pub fn final(self: *Sha1, out: *[digest_len]u8) void {
        mdPad(64, 8, true, &self.bb, self, compress);
        for (self.h, 0..) |v, i| std.mem.writeInt(u32, out[4 * i ..][0..4], v, .big);
    }
};

pub const Sha256 = struct {
    pub const digest_len = 32;
    h: [8]u32 = .{ 0x6a09e667, 0xbb67ae85, 0x3c6ef372, 0xa54ff53a, 0x510e527f, 0x9b05688c, 0x1f83d9ab, 0x5be0cd19 },
    bb: BlockBuffer(64) = .{},

    const k = [64]u32{
        0x428a2f98, 0x71374491, 0xb5c0fbcf, 0xe9b5dba5, 0x3956c25b, 0x59f111f1, 0x923f82a4, 0xab1c5ed5,
        0xd807aa98, 0x12835b01, 0x243185be, 0x550c7dc3, 0x72be5d74, 0x80deb1fe, 0x9bdc06a7, 0xc19bf174,
        0xe49b69c1, 0xefbe4786, 0x0fc19dc6, 0x240ca1cc, 0x2de92c6f, 0x4a7484aa, 0x5cb0a9dc, 0x76f988da,
        0x983e5152, 0xa831c66d, 0xb00327c8, 0xbf597fc7, 0xc6e00bf3, 0xd5a79147, 0x06ca6351, 0x14292967,
        0x27b70a85, 0x2e1b2138, 0x4d2c6dfc, 0x53380d13, 0x650a7354, 0x766a0abb, 0x81c2c92e, 0x92722c85,
        0xa2bfe8a1, 0xa81a664b, 0xc24b8b70, 0xc76c51a3, 0xd192e819, 0xd6990624, 0xf40e3585, 0x106aa070,
        0x19a4c116, 0x1e376c08, 0x2748774c, 0x34b0bcb5, 0x391c0cb3, 0x4ed8aa4a, 0x5b9cca4f, 0x682e6ff3,
        0x748f82ee, 0x78a5636f, 0x84c87814, 0x8cc70208, 0x90befffa, 0xa4506ceb, 0xbef9a3f7, 0xc67178f2,
    };

    fn compress(self: *Sha256, block: *const [64]u8) void {
        const rotr = std.math.rotr;
        var w: [64]u32 = undefined;
        for (0..16) |i| w[i] = std.mem.readInt(u32, block[4 * i ..][0..4], .big);
        for (16..64) |i| {
            const s0 = rotr(u32, w[i - 15], 7) ^ rotr(u32, w[i - 15], 18) ^ (w[i - 15] >> 3);
            const s1 = rotr(u32, w[i - 2], 17) ^ rotr(u32, w[i - 2], 19) ^ (w[i - 2] >> 10);
            w[i] = w[i - 16] +% s0 +% w[i - 7] +% s1;
        }
        var v = self.h;
        for (0..64) |i| {
            const S1 = rotr(u32, v[4], 6) ^ rotr(u32, v[4], 11) ^ rotr(u32, v[4], 25);
            const ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const t1 = v[7] +% S1 +% ch +% k[i] +% w[i];
            const S0 = rotr(u32, v[0], 2) ^ rotr(u32, v[0], 13) ^ rotr(u32, v[0], 22);
            const maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const t2 = S0 +% maj;
            // A fresh array: assigning a literal to v in place would alias its own elements.
            const next = [8]u32{ t1 +% t2, v[0], v[1], v[2], v[3] +% t1, v[4], v[5], v[6] };
            v = next;
        }
        for (&self.h, v) |*h, x| h.* +%= x;
    }

    pub fn init() Sha256 {
        return .{};
    }

    pub fn update(self: *Sha256, bytes: []const u8) void {
        self.bb.feed(bytes, self, compress);
    }

    pub fn final(self: *Sha256, out: *[digest_len]u8) void {
        mdPad(64, 8, true, &self.bb, self, compress);
        for (self.h, 0..) |x, i| std.mem.writeInt(u32, out[4 * i ..][0..4], x, .big);
    }
};

pub const Sha512 = struct {
    pub const digest_len = 64;
    h: [8]u64 = .{ 0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179 },
    bb: BlockBuffer(128) = .{},

    const k = [80]u64{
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
    };

    fn compress(self: *Sha512, block: *const [128]u8) void {
        const rotr = std.math.rotr;
        var w: [80]u64 = undefined;
        for (0..16) |i| w[i] = std.mem.readInt(u64, block[8 * i ..][0..8], .big);
        for (16..80) |i| {
            const s0 = rotr(u64, w[i - 15], 1) ^ rotr(u64, w[i - 15], 8) ^ (w[i - 15] >> 7);
            const s1 = rotr(u64, w[i - 2], 19) ^ rotr(u64, w[i - 2], 61) ^ (w[i - 2] >> 6);
            w[i] = w[i - 16] +% s0 +% w[i - 7] +% s1;
        }
        var v = self.h;
        for (0..80) |i| {
            const S1 = rotr(u64, v[4], 14) ^ rotr(u64, v[4], 18) ^ rotr(u64, v[4], 41);
            const ch = (v[4] & v[5]) ^ (~v[4] & v[6]);
            const t1 = v[7] +% S1 +% ch +% k[i] +% w[i];
            const S0 = rotr(u64, v[0], 28) ^ rotr(u64, v[0], 34) ^ rotr(u64, v[0], 39);
            const maj = (v[0] & v[1]) ^ (v[0] & v[2]) ^ (v[1] & v[2]);
            const next = [8]u64{ t1 +% S0 +% maj, v[0], v[1], v[2], v[3] +% t1, v[4], v[5], v[6] };
            v = next;
        }
        for (&self.h, v) |*h, x| h.* +%= x;
    }

    pub fn init() Sha512 {
        return .{};
    }

    pub fn update(self: *Sha512, bytes: []const u8) void {
        self.bb.feed(bytes, self, compress);
    }

    pub fn final(self: *Sha512, out: *[digest_len]u8) void {
        mdPad(128, 16, true, &self.bb, self, compress);
        for (self.h, 0..) |x, i| std.mem.writeInt(u64, out[8 * i ..][0..8], x, .big);
    }
};

/// BLAKE2b with a 64-byte digest and no key (RFC 7693).
pub const Blake2b = struct {
    pub const digest_len = 64;
    h: [8]u64 = iv,
    buf: [128]u8 = undefined,
    len: usize = 0,
    total: u128 = 0,

    const iv = [8]u64{ 0x6a09e667f3bcc908, 0xbb67ae8584caa73b, 0x3c6ef372fe94f82b, 0xa54ff53a5f1d36f1, 0x510e527fade682d1, 0x9b05688c2b3e6c1f, 0x1f83d9abfb41bd6b, 0x5be0cd19137e2179 };
    const sigma = [12][16]u4{
        .{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
        .{ 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
        .{ 11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4 },
        .{ 7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8 },
        .{ 9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13 },
        .{ 2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9 },
        .{ 12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11 },
        .{ 13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10 },
        .{ 6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5 },
        .{ 10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0 },
        .{ 0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15 },
        .{ 14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3 },
    };

    pub fn init() Blake2b {
        var b = Blake2b{};
        b.h[0] ^= 0x01010000 ^ digest_len;
        return b;
    }

    fn compress(self: *Blake2b, block: *const [128]u8, last: bool) void {
        const rotr = std.math.rotr;
        var m: [16]u64 = undefined;
        for (&m, 0..) |*x, i| x.* = std.mem.readInt(u64, block[8 * i ..][0..8], .little);
        var v: [16]u64 = undefined;
        v[0..8].* = self.h;
        v[8..16].* = iv;
        v[12] ^= @truncate(self.total);
        v[13] ^= @truncate(self.total >> 64);
        if (last) v[14] = ~v[14];
        for (sigma) |s| {
            const G = struct {
                fn g(x: *[16]u64, a: usize, b: usize, c: usize, d: usize, p: u64, q: u64) void {
                    x[a] = x[a] +% x[b] +% p;
                    x[d] = rotr(u64, x[d] ^ x[a], 32);
                    x[c] = x[c] +% x[d];
                    x[b] = rotr(u64, x[b] ^ x[c], 24);
                    x[a] = x[a] +% x[b] +% q;
                    x[d] = rotr(u64, x[d] ^ x[a], 16);
                    x[c] = x[c] +% x[d];
                    x[b] = rotr(u64, x[b] ^ x[c], 63);
                }
            }.g;
            G(&v, 0, 4, 8, 12, m[s[0]], m[s[1]]);
            G(&v, 1, 5, 9, 13, m[s[2]], m[s[3]]);
            G(&v, 2, 6, 10, 14, m[s[4]], m[s[5]]);
            G(&v, 3, 7, 11, 15, m[s[6]], m[s[7]]);
            G(&v, 0, 5, 10, 15, m[s[8]], m[s[9]]);
            G(&v, 1, 6, 11, 12, m[s[10]], m[s[11]]);
            G(&v, 2, 7, 8, 13, m[s[12]], m[s[13]]);
            G(&v, 3, 4, 9, 14, m[s[14]], m[s[15]]);
        }
        for (&self.h, 0..) |*h, i| h.* ^= v[i] ^ v[i + 8];
    }

    pub fn update(self: *Blake2b, bytes: []const u8) void {
        // The final block must be compressed with the `last` flag, so a full
        // buffer is only compressed once more input arrives.
        var b = bytes;
        while (b.len > 0) {
            if (self.len == 128) {
                self.total += 128;
                self.compress(&self.buf, false);
                self.len = 0;
            }
            const n = @min(128 - self.len, b.len);
            @memcpy(self.buf[self.len..][0..n], b[0..n]);
            self.len += n;
            b = b[n..];
        }
    }

    pub fn final(self: *Blake2b, out: *[digest_len]u8) void {
        self.total += self.len;
        @memset(self.buf[self.len..], 0);
        self.compress(&self.buf, true);
        for (self.h, 0..) |x, i| std.mem.writeInt(u64, out[8 * i ..][0..8], x, .little);
    }
};

// ---------------------------------------------------------------- digest lines

/// Lowercase hexadecimal of bytes, written to out (2 * bytes.len long).
pub fn hexLower(out: []u8, bytes: []const u8) void {
    const digits = "0123456789abcdef";
    for (bytes, 0..) |b, i| {
        out[2 * i] = digits[b >> 4];
        out[2 * i + 1] = digits[b & 15];
    }
}

/// True when a name must be printed escaped (it contains `\` or LF).
pub fn needsEscape(name: []const u8) bool {
    return std.mem.indexOfAny(u8, name, "\\\n") != null;
}

/// Appends name with `\` written as `\\` and LF as `\n`.
pub fn appendEscaped(gpa: std.mem.Allocator, out: *std.ArrayList(u8), name: []const u8) std.mem.Allocator.Error!void {
    for (name) |c| switch (c) {
        '\\' => try out.appendSlice(gpa, "\\\\"),
        '\n' => try out.appendSlice(gpa, "\\n"),
        else => try out.append(gpa, c),
    };
}

pub const CheckLine = struct {
    /// The expected digest as written (either case).
    hex: []const u8,
    /// The file name, unescaped.
    name: []const u8,
};

/// Parses `HEX  NAME` or `HEX *NAME` (optionally `\`-prefixed with an
/// escaped name) for a digest of hexlen digits; null when improperly
/// formatted. An unescaped name is stored in scratch.
pub fn parseCheckLine(gpa: std.mem.Allocator, line: []const u8, hexlen: usize, scratch: *std.ArrayList(u8)) std.mem.Allocator.Error!?CheckLine {
    const esc = line.len > 0 and line[0] == '\\';
    const s = if (esc) line[1..] else line;
    if (s.len < hexlen + 3) return null;
    const hex = s[0..hexlen];
    for (hex) |c| if (!std.ascii.isHex(c)) return null;
    if (!(s[hexlen] == ' ' and (s[hexlen + 1] == ' ' or s[hexlen + 1] == '*'))) return null;
    const name = s[hexlen + 2 ..];
    if (!esc) return .{ .hex = hex, .name = name };
    scratch.clearRetainingCapacity();
    var i: usize = 0;
    while (i < name.len) : (i += 1) {
        if (name[i] != '\\') {
            try scratch.append(gpa, name[i]);
            continue;
        }
        if (i + 1 >= name.len) return null;
        i += 1;
        switch (name[i]) {
            '\\' => try scratch.append(gpa, '\\'),
            'n' => try scratch.append(gpa, '\n'),
            else => return null,
        }
    }
    if (scratch.items.len == 0) return null;
    return .{ .hex = hex, .name = scratch.items };
}
