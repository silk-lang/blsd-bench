//! Portable kernels (spec/m2.md section 2): ordinary loops over checked
//! slices, one worker, no `unsafe`.

use crate::view::{AxisTap, View, ViewMut};

/// Luma coefficients shared by the portable and vector kernels (spec/m1.md).
pub const GRAY_R: u32 = 77;
pub const GRAY_G: u32 = 150;
pub const GRAY_B: u32 = 29;

#[inline]
pub fn luma(r: u32, g: u32, b: u32) -> u32 {
    (GRAY_R * r + GRAY_G * g + GRAY_B * b + 128) >> 8
}

pub fn gray(src: &View, dst: &mut ViewMut) {
    for y in 0..src.height {
        let s = src.row(y);
        let d = dst.row_mut(y);
        for x in 0..src.width {
            let v = luma(s[4 * x] as u32, s[4 * x + 1] as u32, s[4 * x + 2] as u32) as u8;
            d[4 * x] = v;
            d[4 * x + 1] = v;
            d[4 * x + 2] = v;
            d[4 * x + 3] = s[4 * x + 3];
        }
    }
}

pub fn composite(bg: &View, fg: &View, dst: &mut ViewMut) {
    for y in 0..bg.height {
        let b = bg.row(y);
        let f = fg.row(y);
        let d = dst.row_mut(y);
        for x in 0..bg.width {
            let a = f[4 * x + 3] as u32;
            let na = 255 - a;
            d[4 * x] = ((f[4 * x] as u32 * a + b[4 * x] as u32 * na + 127) / 255) as u8;
            d[4 * x + 1] = ((f[4 * x + 1] as u32 * a + b[4 * x + 1] as u32 * na + 127) / 255) as u8;
            d[4 * x + 2] = ((f[4 * x + 2] as u32 * a + b[4 * x + 2] as u32 * na + 127) / 255) as u8;
            d[4 * x + 3] = 255;
        }
    }
}

#[inline]
pub fn clampi(v: i64, n: usize) -> usize {
    if v < 0 {
        0
    } else if v >= n as i64 {
        n - 1
    } else {
        v as usize
    }
}

/// `tmp`: width*height*4 unsigned 16-bit horizontal sums, contiguous.
pub fn blur(src: &View, tmp: &mut [u16], dst: &mut ViewMut) {
    let w = src.width;
    let h = src.height;
    let n = w * 4;
    for y in 0..h {
        let s = src.row(y);
        let t = &mut tmp[y * n..(y + 1) * n];
        for x in 0..w {
            let x0 = clampi(x as i64 - 2, w);
            let x1 = clampi(x as i64 - 1, w);
            let x3 = clampi(x as i64 + 1, w);
            let x4 = clampi(x as i64 + 2, w);
            for c in 0..4 {
                t[4 * x + c] = (s[4 * x0 + c] as u32
                    + 4 * s[4 * x1 + c] as u32
                    + 6 * s[4 * x + c] as u32
                    + 4 * s[4 * x3 + c] as u32
                    + s[4 * x4 + c] as u32) as u16;
            }
        }
    }
    for y in 0..h {
        let r0 = &tmp[clampi(y as i64 - 2, h) * n..][..n];
        let r1 = &tmp[clampi(y as i64 - 1, h) * n..][..n];
        let r2 = &tmp[y * n..][..n];
        let r3 = &tmp[clampi(y as i64 + 1, h) * n..][..n];
        let r4 = &tmp[clampi(y as i64 + 2, h) * n..][..n];
        let d = dst.row_mut(y);
        for i in 0..n {
            let s = r0[i] as u32 + 4 * r1[i] as u32 + 6 * r2[i] as u32 + 4 * r3[i] as u32 + r4[i] as u32;
            d[i] = ((s + 128) >> 8) as u8;
        }
    }
}

pub fn histogram(src: &View, counts: &mut [u32; 256]) {
    for i in 0..256 {
        counts[i] = 0;
    }
    for y in 0..src.height {
        let s = src.row(y);
        for x in 0..src.width {
            counts[luma(s[4 * x] as u32, s[4 * x + 1] as u32, s[4 * x + 2] as u32) as usize] += 1;
        }
    }
}

pub fn copy(src: &View, dst: &mut ViewMut) {
    for y in 0..src.height {
        let s = src.row(y);
        let d = dst.row_mut(y);
        for i in 0..src.width * 4 {
            d[i] = s[i];
        }
    }
}

fn floor_div(a: i64, b: i64) -> i64 {
    let mut q = a / b;
    if a % b != 0 && ((a < 0) != (b < 0)) {
        q -= 1;
    }
    q
}

/// Fills `t[0..d]` for source length `s` and destination length `d`.
pub fn resize_table(s: u32, d: u32, t: &mut [AxisTap]) {
    let hi = (s as i64 - 1) * 256;
    for i in 0..d as usize {
        let mut q = floor_div(((2 * i as i64 + 1) * s as i64 - d as i64) * 256, 2 * d as i64);
        if q < 0 {
            q = 0;
        }
        if q > hi {
            q = hi;
        }
        let i0 = (q / 256) as u32;
        t[i].i0 = i0;
        t[i].i1 = if i0 + 1 < s { i0 + 1 } else { s - 1 };
        t[i].w1 = (q % 256) as u32;
        t[i].w0 = 256 - t[i].w1;
    }
}

pub fn resize(src: &View, xt: &[AxisTap], yt: &[AxisTap], dst: &mut ViewMut) {
    for y in 0..dst.height {
        let s0 = src.row(yt[y].i0 as usize);
        let s1 = src.row(yt[y].i1 as usize);
        let wy0 = yt[y].w0;
        let wy1 = yt[y].w1;
        let dw = dst.width;
        let d = dst.row_mut(y);
        for x in 0..dw {
            let a = 4 * xt[x].i0 as usize;
            let b = 4 * xt[x].i1 as usize;
            let w00 = wy0 * xt[x].w0;
            let w01 = wy0 * xt[x].w1;
            let w10 = wy1 * xt[x].w0;
            let w11 = wy1 * xt[x].w1;
            for c in 0..4 {
                let sum = w00 * s0[a + c] as u32
                    + w01 * s0[b + c] as u32
                    + w10 * s1[a + c] as u32
                    + w11 * s1[b + c] as u32;
                d[4 * x + c] = ((sum + 32768) >> 16) as u8;
            }
        }
    }
}

pub fn transpose(src: &View, dst: &mut ViewMut) {
    for y in 0..src.height {
        let s = src.row(y);
        for x in 0..src.width {
            let d = &mut dst.row_mut(x)[4 * y..4 * y + 4];
            d[0] = s[4 * x];
            d[1] = s[4 * x + 1];
            d[2] = s[4 * x + 2];
            d[3] = s[4 * x + 3];
        }
    }
}
