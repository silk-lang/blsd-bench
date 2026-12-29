//! Vector kernels (spec/m3.md): Zig @Vector types, 128 bits (x86-64
//! baseline = SSE2), the same lanes, steps, body conditions and scalar tails
//! as the C port's src/vector.c. Loads and stores go through 16-byte array
//! copies of slices (unaligned). Lane arithmetic uses wrapping operators,
//! like the SSE2 instructions they stand for; every intermediate fits its
//! lane (spec/m3.md identities), so the results are exact.

const std = @import("std");
const view = @import("view.zig");
const kernels = @import("kernels.zig");
const View = view.View;
const MutView = view.MutView;

const U8x16 = @Vector(16, u8);
const U16x8 = @Vector(8, u16);
const U32x4 = @Vector(4, u32);

pub const kernel_name = "zig-vector-128";

/// The kernel name for `op`, or null when this build has no vector form.
pub fn kernelName(op: []const u8) ?[]const u8 {
    const ops = [_][]const u8{ "gray", "composite", "blur", "pipeline" };
    for (ops) |o| if (std.mem.eql(u8, op, o)) return kernel_name;
    return null;
}

inline fn load8(s: []const u8, i: usize) U8x16 {
    return s[i..][0..16].*;
}

inline fn store8(d: []u8, i: usize, v: U8x16) void {
    d[i..][0..16].* = v;
}

inline fn load16(s: []const u16, i: usize) U16x8 {
    return s[i..][0..8].*;
}

inline fn store16(d: []u16, i: usize, v: U16x8) void {
    d[i..][0..8].* = v;
}

/// Zero-extends bytes 0..7 (lo) or 8..15 (hi) to eight 16-bit lanes.
inline fn widenLo(v: U8x16) U16x8 {
    const h: @Vector(8, u8) = @shuffle(u8, v, undefined, @Vector(8, i32){ 0, 1, 2, 3, 4, 5, 6, 7 });
    return @intCast(h);
}

inline fn widenHi(v: U8x16) U16x8 {
    const h: @Vector(8, u8) = @shuffle(u8, v, undefined, @Vector(8, i32){ 8, 9, 10, 11, 12, 13, 14, 15 });
    return @intCast(h);
}

/// Narrows two 8-lane halves (every lane <= 255) to 16 bytes, lo first.
inline fn pack(lo: U16x8, hi: U16x8) U8x16 {
    const l: @Vector(8, u8) = @truncate(lo);
    const h: @Vector(8, u8) = @truncate(hi);
    return @shuffle(u8, l, h, @Vector(16, i32){ 0, 1, 2, 3, 4, 5, 6, 7, -1, -2, -3, -4, -5, -6, -7, -8 });
}

/// 4 pixels per step in 32-bit lanes; the multiplies are 16-bit (lanes
/// viewed as u16x8, high halves zero), exact because every channel is below
/// 256 and every product below 65536.
pub fn gray(src: View, dst: MutView) void {
    const m8: U32x4 = @splat(0xff);
    const ma: U32x4 = @splat(0xff000000);
    const cr: U16x8 = @bitCast(@as(U32x4, @splat(kernels.gray_r)));
    const cg: U16x8 = @bitCast(@as(U32x4, @splat(kernels.gray_g)));
    const cb: U16x8 = @bitCast(@as(U32x4, @splat(kernels.gray_b)));
    const rnd: U32x4 = @splat(128);
    const w: usize = src.width;
    for (0..src.height) |y| {
        const s = src.row(y);
        const d = dst.row(y);
        var x: usize = 0;
        while (x + 4 <= w) : (x += 4) {
            const v: U32x4 = @bitCast(load8(s, 4 * x));
            const r: U16x8 = @bitCast(v & m8);
            const g: U16x8 = @bitCast((v >> @splat(8)) & m8);
            const b: U16x8 = @bitCast((v >> @splat(16)) & m8);
            const pr: U32x4 = @bitCast(r *% cr);
            const pg: U32x4 = @bitCast(g *% cg);
            const pb: U32x4 = @bitCast(b *% cb);
            const l = ((pr +% pg) +% (pb +% rnd)) >> @splat(8);
            var o = (l | (l << @splat(8))) | (l << @splat(16));
            o |= v & ma;
            store8(d, 4 * x, @bitCast(o));
        }
        while (x < w) : (x += 1) {
            const l: u8 = @truncate(kernels.luma(s[4 * x], s[4 * x + 1], s[4 * x + 2]));
            d[4 * x] = l;
            d[4 * x + 1] = l;
            d[4 * x + 2] = l;
            d[4 * x + 3] = s[4 * x + 3];
        }
    }
}

/// t = fg*a + bg*(255-a) <= 65025 in 16-bit lanes; floor((t+127)/255)
/// equals (u + (u >> 8)) >> 8 with u = t + 128 for every t in 0..65025
/// (checked exhaustively by tests/test_identities.py).
inline fn comp2(f: U16x8, b: U16x8) U16x8 {
    const a = @shuffle(u16, f, undefined, @Vector(8, i32){ 3, 3, 3, 3, 7, 7, 7, 7 });
    const na = @as(U16x8, @splat(255)) -% a;
    const t = (f *% a) +% (b *% na);
    const u = t +% @as(U16x8, @splat(128));
    return (u +% (u >> @splat(8))) >> @splat(8);
}

pub fn composite(bg: View, fg: View, dst: MutView) void {
    const ma: U32x4 = @splat(0xff000000);
    const w: usize = bg.width;
    for (0..bg.height) |y| {
        const b = bg.row(y);
        const f = fg.row(y);
        const d = dst.row(y);
        var x: usize = 0;
        while (x + 4 <= w) : (x += 4) {
            const fv = load8(f, 4 * x);
            const bv = load8(b, 4 * x);
            const lo = comp2(widenLo(fv), widenLo(bv));
            const hi = comp2(widenHi(fv), widenHi(bv));
            const o = @as(U32x4, @bitCast(pack(lo, hi))) | ma;
            store8(d, 4 * x, @bitCast(o));
        }
        while (x < w) : (x += 1) {
            const a: u32 = f[4 * x + 3];
            const na: u32 = 255 - a;
            for (0..3) |c| d[4 * x + c] = @intCast((f[4 * x + c] * a + b[4 * x + c] * na + 127) / 255);
            d[4 * x + 3] = 255;
        }
    }
}

inline fn scalarH(s: []const u8, w: u32, x: usize, t: []u16) void {
    const xi: i64 = @intCast(x);
    const x0 = kernels.clampi(xi - 2, w);
    const x1 = kernels.clampi(xi - 1, w);
    const x3 = kernels.clampi(xi + 1, w);
    const x4 = kernels.clampi(xi + 2, w);
    for (0..4) |c| {
        const sum: u32 = @as(u32, s[4 * x0 + c]) + 4 * @as(u32, s[4 * x1 + c]) + 6 * @as(u32, s[4 * x + c]) +
            4 * @as(u32, s[4 * x3 + c]) + @as(u32, s[4 * x4 + c]);
        t[4 * x + c] = @intCast(sum);
    }
}

/// a + e + 4(b + d) + 4c + 2c
inline fn hsum(a: U16x8, b: U16x8, c: U16x8, d: U16x8, e: U16x8) U16x8 {
    const r = (a +% e) +% ((b +% d) << @splat(2));
    return r +% ((c << @splat(2)) +% (c << @splat(1)));
}

/// Horizontal: columns 0 and 1 scalar, then 4 interior pixels per step
/// while x + 6 <= w (16-byte loads at byte offsets -8, -4, 0, +4, +8, each
/// widened to two 8-lane halves), then scalar clamped columns. Vertical: 16
/// bytes per step; every sum fits 16-bit lanes (<= 65280 + 128).
pub fn blur(src: View, tmp: []u16, dst: MutView) void {
    const rnd: U16x8 = @splat(128);
    const w = src.width;
    const h = src.height;
    const n: usize = @as(usize, w) * 4;
    for (0..h) |y| {
        const s = src.row(y);
        const t = tmp[y * n .. y * n + n];
        var x: usize = 0;
        while (x < w and x < 2) : (x += 1) scalarH(s, w, x, t);
        while (x + 6 <= w) : (x += 4) {
            const p = 4 * x;
            const va = load8(s, p - 8);
            const vb = load8(s, p - 4);
            const vc = load8(s, p);
            const vd = load8(s, p + 4);
            const ve = load8(s, p + 8);
            const lo = hsum(widenLo(va), widenLo(vb), widenLo(vc), widenLo(vd), widenLo(ve));
            const hi = hsum(widenHi(va), widenHi(vb), widenHi(vc), widenHi(vd), widenHi(ve));
            store16(t, p, lo);
            store16(t, p + 8, hi);
        }
        while (x < w) : (x += 1) scalarH(s, w, x, t);
    }
    for (0..h) |y| {
        const yi: i64 = @intCast(y);
        const o0 = kernels.clampi(yi - 2, h) * n;
        const o1 = kernels.clampi(yi - 1, h) * n;
        const o3 = kernels.clampi(yi + 1, h) * n;
        const o4 = kernels.clampi(yi + 2, h) * n;
        const r0 = tmp[o0 .. o0 + n];
        const r1 = tmp[o1 .. o1 + n];
        const r2 = tmp[y * n .. y * n + n];
        const r3 = tmp[o3 .. o3 + n];
        const r4 = tmp[o4 .. o4 + n];
        const d = dst.row(y);
        var i: usize = 0;
        while (i + 16 <= n) : (i += 16) {
            var o: [2]U16x8 = undefined;
            inline for (0..2) |k| {
                const j = i + 8 * k;
                const sum = hsum(load16(r0, j), load16(r1, j), load16(r2, j), load16(r3, j), load16(r4, j));
                o[k] = (sum +% rnd) >> @splat(8);
            }
            store8(d, i, pack(o[0], o[1]));
        }
        while (i < n) : (i += 1) {
            const sum: u32 = @as(u32, r0[i]) + 4 * @as(u32, r1[i]) + 6 * @as(u32, r2[i]) + 4 * @as(u32, r3[i]) + @as(u32, r4[i]);
            d[i] = @intCast((sum + 128) >> 8);
        }
    }
}
