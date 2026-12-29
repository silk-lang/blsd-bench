//! Portable kernels (spec/m2.md section 2): ordinary loops, one worker,
//! normal slice indexing with Zig's default safety checks left on.

const view = @import("view.zig");
const View = view.View;
const MutView = view.MutView;
const AxisTap = view.AxisTap;

/// Luma coefficients shared by the portable and vector kernels (spec/m1.md).
pub const gray_r: u32 = 77;
pub const gray_g: u32 = 150;
pub const gray_b: u32 = 29;

pub inline fn luma(r: u32, g: u32, b: u32) u32 {
    return (gray_r * r + gray_g * g + gray_b * b + 128) >> 8;
}

pub fn gray(src: View, dst: MutView) void {
    for (0..src.height) |y| {
        const s = src.row(y);
        const d = dst.row(y);
        for (0..src.width) |x| {
            const v: u8 = @truncate(luma(s[4 * x], s[4 * x + 1], s[4 * x + 2]));
            d[4 * x] = v;
            d[4 * x + 1] = v;
            d[4 * x + 2] = v;
            d[4 * x + 3] = s[4 * x + 3];
        }
    }
}

pub fn composite(bg: View, fg: View, dst: MutView) void {
    for (0..bg.height) |y| {
        const b = bg.row(y);
        const f = fg.row(y);
        const d = dst.row(y);
        for (0..bg.width) |x| {
            const a: u32 = f[4 * x + 3];
            const na: u32 = 255 - a;
            d[4 * x] = @intCast((f[4 * x] * a + b[4 * x] * na + 127) / 255);
            d[4 * x + 1] = @intCast((f[4 * x + 1] * a + b[4 * x + 1] * na + 127) / 255);
            d[4 * x + 2] = @intCast((f[4 * x + 2] * a + b[4 * x + 2] * na + 127) / 255);
            d[4 * x + 3] = 255;
        }
    }
}

/// clamp(v, 0, n-1)
pub inline fn clampi(v: i64, n: u32) usize {
    return if (v < 0) 0 else if (v >= n) n - 1 else @intCast(v);
}

/// tmp: width*height*4 unsigned 16-bit horizontal sums, contiguous.
pub fn blur(src: View, tmp: []u16, dst: MutView) void {
    const w = src.width;
    const h = src.height;
    const n: usize = @as(usize, w) * 4;
    for (0..h) |y| {
        const s = src.row(y);
        const t = tmp[y * n .. y * n + n];
        for (0..w) |x| {
            const xi: i64 = @intCast(x);
            const x0 = clampi(xi - 2, w);
            const x1 = clampi(xi - 1, w);
            const x3 = clampi(xi + 1, w);
            const x4 = clampi(xi + 2, w);
            for (0..4) |c| {
                const sum: u32 = @as(u32, s[4 * x0 + c]) + 4 * @as(u32, s[4 * x1 + c]) + 6 * @as(u32, s[4 * x + c]) +
                    4 * @as(u32, s[4 * x3 + c]) + @as(u32, s[4 * x4 + c]);
                t[4 * x + c] = @intCast(sum);
            }
        }
    }
    for (0..h) |y| {
        const yi: i64 = @intCast(y);
        const o0 = clampi(yi - 2, h) * n;
        const o1 = clampi(yi - 1, h) * n;
        const o3 = clampi(yi + 1, h) * n;
        const o4 = clampi(yi + 2, h) * n;
        const r0 = tmp[o0 .. o0 + n];
        const r1 = tmp[o1 .. o1 + n];
        const r2 = tmp[y * n .. y * n + n];
        const r3 = tmp[o3 .. o3 + n];
        const r4 = tmp[o4 .. o4 + n];
        const d = dst.row(y);
        for (0..n) |i| {
            const sum: u32 = @as(u32, r0[i]) + 4 * @as(u32, r1[i]) + 6 * @as(u32, r2[i]) + 4 * @as(u32, r3[i]) + @as(u32, r4[i]);
            d[i] = @intCast((sum + 128) >> 8);
        }
    }
}

pub fn histogram(src: View, counts: *[256]u32) void {
    for (counts) |*c| c.* = 0;
    for (0..src.height) |y| {
        const s = src.row(y);
        for (0..src.width) |x| counts[luma(s[4 * x], s[4 * x + 1], s[4 * x + 2])] += 1;
    }
}

pub fn copy(src: View, dst: MutView) void {
    for (0..src.height) |y| {
        const s = src.row(y);
        const d = dst.row(y);
        for (0..@as(usize, src.width) * 4) |i| d[i] = s[i];
    }
}

pub fn resizeTable(s: u32, d: u32, t: []AxisTap) void {
    const si: i64 = s;
    const di: i64 = d;
    const hi: i64 = (si - 1) * 256;
    for (0..d) |i| {
        const ii: i64 = @intCast(i);
        var q: i64 = @divFloor(((2 * ii + 1) * si - di) * 256, 2 * di);
        if (q < 0) q = 0;
        if (q > hi) q = hi;
        const first: u32 = @intCast(@divFloor(q, 256));
        t[i].i0 = first;
        t[i].i1 = if (first + 1 < s) first + 1 else s - 1;
        t[i].w1 = @intCast(@mod(q, 256));
        t[i].w0 = 256 - t[i].w1;
    }
}

pub fn resize(src: View, xt: []const AxisTap, yt: []const AxisTap, dst: MutView) void {
    for (0..dst.height) |y| {
        const s0 = src.row(yt[y].i0);
        const s1 = src.row(yt[y].i1);
        const wy0 = yt[y].w0;
        const wy1 = yt[y].w1;
        const d = dst.row(y);
        for (0..dst.width) |x| {
            const a: usize = 4 * @as(usize, xt[x].i0);
            const b: usize = 4 * @as(usize, xt[x].i1);
            const w00 = wy0 * xt[x].w0;
            const w01 = wy0 * xt[x].w1;
            const w10 = wy1 * xt[x].w0;
            const w11 = wy1 * xt[x].w1;
            for (0..4) |c| {
                const sum: u32 = w00 * s0[a + c] + w01 * s0[b + c] + w10 * s1[a + c] + w11 * s1[b + c];
                d[4 * x + c] = @intCast((sum + 32768) >> 16);
            }
        }
    }
}

pub fn transpose(src: View, dst: MutView) void {
    for (0..src.height) |y| {
        const s = src.row(y);
        for (0..src.width) |x| {
            const d = dst.row(x)[4 * y ..][0..4];
            d[0] = s[4 * x];
            d[1] = s[4 * x + 1];
            d[2] = s[4 * x + 2];
            d[3] = s[4 * x + 3];
        }
    }
}
