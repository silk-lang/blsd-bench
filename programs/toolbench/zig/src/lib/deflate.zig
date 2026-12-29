//! DEFLATE (RFC 1951): inflate of stored, fixed and dynamic blocks, and the
//! exact single-block fixed-Huffman LZ77 compressor of spec/full.md.
const std = @import("std");
const Allocator = std.mem.Allocator;

const len_base = [29]u16{ 3, 4, 5, 6, 7, 8, 9, 10, 11, 13, 15, 17, 19, 23, 27, 31, 35, 43, 51, 59, 67, 83, 99, 115, 131, 163, 195, 227, 258 };
const len_extra = [29]u4{ 0, 0, 0, 0, 0, 0, 0, 0, 1, 1, 1, 1, 2, 2, 2, 2, 3, 3, 3, 3, 4, 4, 4, 4, 5, 5, 5, 5, 0 };
const dist_base = [30]u16{ 1, 2, 3, 4, 5, 7, 9, 13, 17, 25, 33, 49, 65, 97, 129, 193, 257, 385, 513, 769, 1025, 1537, 2049, 3073, 4097, 6145, 8193, 12289, 16385, 24577 };
const dist_extra = [30]u4{ 0, 0, 0, 0, 1, 1, 2, 2, 3, 3, 4, 4, 5, 5, 6, 6, 7, 7, 8, 8, 9, 9, 10, 10, 11, 11, 12, 12, 13, 13 };

// ---------------------------------------------------------------- compressor

const BitWriter = struct {
    out: *std.ArrayList(u8),
    gpa: Allocator,
    acc: u64 = 0,
    n: u6 = 0,

    /// count bits of v, least significant first.
    fn bits(w: *BitWriter, v: u32, count: u6) Allocator.Error!void {
        w.acc |= @as(u64, v) << w.n;
        w.n += count;
        while (w.n >= 8) {
            try w.out.append(w.gpa, @truncate(w.acc));
            w.acc >>= 8;
            w.n -= 8;
        }
    }

    /// A Huffman code, most significant bit first.
    fn code(w: *BitWriter, c: u32, len: u6) Allocator.Error!void {
        var rev: u32 = 0;
        var x = c;
        for (0..len) |_| {
            rev = rev << 1 | (x & 1);
            x >>= 1;
        }
        try w.bits(rev, len);
    }

    fn finish(w: *BitWriter) Allocator.Error!void {
        if (w.n > 0) try w.out.append(w.gpa, @truncate(w.acc));
    }
};

fn fixedLit(w: *BitWriter, v: u32) Allocator.Error!void {
    if (v < 144) return w.code(0x30 + v, 8);
    if (v < 256) return w.code(0x190 + v - 144, 9);
    if (v < 280) return w.code(v - 256, 7);
    return w.code(0xC0 + v - 280, 8);
}

const hash_bits = 16;

fn hash3(d: []const u8, p: usize) usize {
    const v = @as(u32, d[p]) << 16 | @as(u32, d[p + 1]) << 8 | d[p + 2];
    return (v *% 2654435761) >> (32 - hash_bits);
}

/// Appends one final fixed-Huffman block holding the LZ77 sequence of data.
pub fn compressFixed(gpa: Allocator, data: []const u8, out: *std.ArrayList(u8)) Allocator.Error!void {
    const n = data.len;
    const none = std.math.maxInt(u32);
    // Hash chains: head[h] is the latest position with hash h, prev[p] the previous one.
    const head = try gpa.alloc(u32, 1 << hash_bits);
    defer gpa.free(head);
    @memset(head, none);
    const prev = try gpa.alloc(u32, n);
    defer gpa.free(prev);
    var w = BitWriter{ .out = out, .gpa = gpa };
    try w.bits(1, 1);
    try w.bits(1, 2);
    var i: usize = 0;
    while (i < n) {
        var best: usize = 0;
        var dist: usize = 0;
        if (n - i >= 3) {
            const maxlen = @min(258, n - i);
            var seen: usize = 0;
            var c = head[hash3(data, i)];
            while (c != none) : (c = prev[c]) {
                const j: usize = c;
                if (i - j > 32768 or seen == 128) break;
                if (data[j] != data[i] or data[j + 1] != data[i + 1] or data[j + 2] != data[i + 2]) continue;
                seen += 1;
                if (best > 0 and data[j + best] != data[i + best]) continue;
                var l: usize = 3;
                while (l < maxlen and data[j + l] == data[i + l]) l += 1;
                if (l > best) {
                    best = l;
                    dist = i - j;
                    if (best == maxlen) break;
                }
            }
        }
        const step: usize = if (best >= 3) best else 1;
        if (best >= 3) {
            var k: usize = 0;
            while (k + 1 < len_base.len and len_base[k + 1] <= best) k += 1;
            if (best == 258) k = 28;
            try fixedLit(&w, @intCast(257 + k));
            try w.bits(@intCast(best - len_base[k]), len_extra[k]);
            var d: usize = 0;
            while (d + 1 < dist_base.len and dist_base[d + 1] <= dist) d += 1;
            try w.code(@intCast(d), 5);
            try w.bits(@intCast(dist - dist_base[d]), dist_extra[d]);
        } else {
            try fixedLit(&w, data[i]);
        }
        for (i..i + step) |p| {
            if (p + 3 > n) break;
            const h = hash3(data, p);
            prev[p] = head[h];
            head[h] = @intCast(p);
        }
        i += step;
    }
    try fixedLit(&w, 256);
    try w.finish();
}

// ---------------------------------------------------------------- inflate

pub const Error = error{ BadData, OutOfMemory };

const BitReader = struct {
    data: []const u8,
    pos: usize = 0,
    acc: u32 = 0,
    n: u5 = 0,

    fn bit(r: *BitReader) Error!u32 {
        if (r.n == 0) {
            if (r.pos >= r.data.len) return error.BadData;
            r.acc = r.data[r.pos];
            r.pos += 1;
            r.n = 8;
        }
        const b = r.acc & 1;
        r.acc >>= 1;
        r.n -= 1;
        return b;
    }

    fn bits(r: *BitReader, count: u5) Error!u32 {
        var v: u32 = 0;
        for (0..count) |k| v |= try r.bit() << @intCast(k);
        return v;
    }

    fn alignByte(r: *BitReader) void {
        r.n = 0;
    }
};

/// Canonical Huffman decoding table (as in zlib's puff).
const Huffman = struct {
    count: [16]u16 = @splat(0),
    symbol: [288]u16 = undefined,

    /// Builds from code lengths with zlib's rules: over-subscribed sets are
    /// rejected; an incomplete set is accepted only for literal/length or
    /// distance codes (`strict` false) that are empty or a single length-1 code.
    fn init(lengths: []const u8, strict: bool) Error!Huffman {
        var h = Huffman{};
        for (lengths) |l| h.count[l] += 1;
        var left: i32 = 1;
        var max: usize = 0;
        for (1..16) |l| {
            left <<= 1;
            left -= h.count[l];
            if (left < 0) return error.BadData;
            if (h.count[l] != 0) max = l;
        }
        if (left > 0 and (strict or max > 1)) return error.BadData;
        var offs: [16]u16 = undefined;
        offs[1] = 0;
        for (1..15) |l| offs[l + 1] = offs[l] + h.count[l];
        for (lengths, 0..) |l, sym| if (l != 0) {
            h.symbol[offs[l]] = @intCast(sym);
            offs[l] += 1;
        };
        return h;
    }

    fn decode(h: *const Huffman, r: *BitReader) Error!u16 {
        var code: i32 = 0;
        var first: i32 = 0;
        var index: i32 = 0;
        for (1..16) |l| {
            code |= @intCast(try r.bit());
            const count: i32 = h.count[l];
            if (code - count < first) return h.symbol[@intCast(index + (code - first))];
            index += count;
            first += count;
            first <<= 1;
            code <<= 1;
        }
        return error.BadData;
    }
};

fn codes(r: *BitReader, out: *std.ArrayList(u8), gpa: Allocator, lit: *const Huffman, dst: *const Huffman) Error!void {
    while (true) {
        const sym = try lit.decode(r);
        if (sym < 256) {
            try out.append(gpa, @intCast(sym));
            continue;
        }
        if (sym == 256) return;
        const li = sym - 257;
        if (li >= 29) return error.BadData;
        const len = len_base[li] + try r.bits(len_extra[li]);
        const ds = try dst.decode(r);
        if (ds >= 30) return error.BadData;
        const dist = dist_base[ds] + try r.bits(dist_extra[ds]);
        if (dist > out.items.len) return error.BadData;
        try out.ensureUnusedCapacity(gpa, len);
        for (0..len) |_| out.appendAssumeCapacity(out.items[out.items.len - dist]);
    }
}

const fixed_lit_table: Huffman = fixedTables()[0];
const fixed_dist_table: Huffman = fixedTables()[1];

fn fixedTables() [2]Huffman {
    @setEvalBranchQuota(100000);
    var l: [288]u8 = undefined;
    for (0..144) |s| l[s] = 8;
    for (144..256) |s| l[s] = 9;
    for (256..280) |s| l[s] = 7;
    for (280..288) |s| l[s] = 8;
    const d: [32]u8 = @splat(5);
    return .{ Huffman.init(&l, false) catch unreachable, Huffman.init(&d, false) catch unreachable };
}

fn dynamic(r: *BitReader, out: *std.ArrayList(u8), gpa: Allocator) Error!void {
    const nlen = try r.bits(5) + 257;
    const ndist = try r.bits(5) + 1;
    const ncode = try r.bits(4) + 4;
    if (nlen > 286 or ndist > 30) return error.BadData;
    const order = [19]u8{ 16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15 };
    var lengths: [320]u8 = @splat(0);
    for (order[0..ncode]) |o| lengths[o] = @intCast(try r.bits(3));
    const lencode = try Huffman.init(lengths[0..19], true);
    var idx: usize = 0;
    while (idx < nlen + ndist) {
        const sym = try lencode.decode(r);
        if (sym < 16) {
            lengths[idx] = @intCast(sym);
            idx += 1;
            continue;
        }
        var v: u8 = 0;
        var rep: u32 = undefined;
        switch (sym) {
            16 => {
                if (idx == 0) return error.BadData;
                v = lengths[idx - 1];
                rep = 3 + try r.bits(2);
            },
            17 => rep = 3 + try r.bits(3),
            else => rep = 11 + try r.bits(7),
        }
        if (idx + rep > nlen + ndist) return error.BadData;
        for (0..rep) |_| {
            lengths[idx] = v;
            idx += 1;
        }
    }
    if (lengths[256] == 0) return error.BadData;
    const lit = try Huffman.init(lengths[0..nlen], false);
    const dst = try Huffman.init(lengths[nlen .. nlen + ndist], false);
    try codes(r, out, gpa, &lit, &dst);
}

/// Inflates a raw deflate stream from the start of data, appending to out;
/// returns the number of input bytes consumed (through the final block's last byte).
pub fn inflate(gpa: Allocator, data: []const u8, out: *std.ArrayList(u8)) Error!usize {
    var r = BitReader{ .data = data };
    while (true) {
        const last = try r.bit();
        switch (try r.bits(2)) {
            0 => {
                r.alignByte();
                if (r.pos + 4 > data.len) return error.BadData;
                const len = std.mem.readInt(u16, data[r.pos..][0..2], .little);
                const nlen = std.mem.readInt(u16, data[r.pos + 2 ..][0..2], .little);
                if (len != ~nlen) return error.BadData;
                r.pos += 4;
                if (r.pos + len > data.len) return error.BadData;
                try out.appendSlice(gpa, data[r.pos..][0..len]);
                r.pos += len;
            },
            1 => try codes(&r, out, gpa, &fixed_lit_table, &fixed_dist_table),
            2 => try dynamic(&r, out, gpa),
            else => return error.BadData,
        }
        if (last == 1) return r.pos;
    }
}

// ---------------------------------------------------------------- gzip framing (RFC 1952)

/// A CRC-32 function (zlib's), supplied by the caller.
pub const CrcFn = fn ([]const u8) u32;

/// Appends the gzip stream of data: fixed header, one fixed-Huffman block,
/// CRC-32 and length.
pub fn gzipCompress(gpa: Allocator, data: []const u8, out: *std.ArrayList(u8), comptime crc: CrcFn) Allocator.Error!void {
    try out.appendSlice(gpa, &.{ 0x1f, 0x8b, 0x08, 0, 0, 0, 0, 0, 0, 0xff });
    try compressFixed(gpa, data, out);
    var t: [8]u8 = undefined;
    std.mem.writeInt(u32, t[0..4], crc(data), .little);
    std.mem.writeInt(u32, t[4..8], @truncate(data.len), .little);
    try out.appendSlice(gpa, &t);
}

/// Appends the decompressed data of every member of a gzip stream;
/// error.BadData for anything else (including empty input).
pub fn gzipDecompress(gpa: Allocator, data: []const u8, out: *std.ArrayList(u8), comptime crc: CrcFn) Error!void {
    const n = data.len;
    if (n == 0) return error.BadData;
    var pos: usize = 0;
    while (pos < n) {
        if (n - pos < 10 or data[pos] != 0x1f or data[pos + 1] != 0x8b or data[pos + 2] != 8) return error.BadData;
        const flg = data[pos + 3];
        if (flg & 0xe0 != 0) return error.BadData;
        var p = pos + 10;
        if (flg & 4 != 0) {
            if (p + 2 > n) return error.BadData;
            const xlen = @as(usize, data[p]) | @as(usize, data[p + 1]) << 8;
            p += 2 + xlen;
        }
        for ([2]u8{ 8, 16 }) |bit| {
            if (flg & bit != 0) {
                if (p > n) return error.BadData;
                const z = std.mem.indexOfScalarPos(u8, data, p, 0) orelse return error.BadData;
                p = z + 1;
            }
        }
        if (flg & 2 != 0) p += 2;
        if (p > n) return error.BadData;
        const start = out.items.len;
        const used = try inflate(gpa, data[p..], out);
        const rest = data[p + used ..];
        if (rest.len < 8) return error.BadData;
        const body = out.items[start..];
        if (std.mem.readInt(u32, rest[0..4], .little) != crc(body) or
            std.mem.readInt(u32, rest[4..8], .little) != @as(u32, @truncate(body.len))) return error.BadData;
        pos = p + used + 8;
    }
}
