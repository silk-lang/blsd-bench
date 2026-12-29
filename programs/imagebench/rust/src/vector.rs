//! Vector kernels (spec/m3.md): SSE2 intrinsics from `core::arch::x86_64`,
//! 128-bit, x86-64 baseline (no extra target features). Loads and stores
//! are unaligned; every one stays inside the row slice it comes from (the
//! body conditions guarantee it). Tails use the scalar formulas.

/// The kernel name reported for `op`, or `None` when this build has no
/// vector implementation of it.
pub fn kernel_name(op: &str) -> Option<&'static str> {
    if cfg!(target_arch = "x86_64") && matches!(op, "gray" | "composite" | "blur" | "pipeline") {
        Some("rust-sse2-128")
    } else {
        None
    }
}

#[cfg(target_arch = "x86_64")]
pub use sse2::{blur, composite, gray};

#[cfg(not(target_arch = "x86_64"))]
pub use fallback::{blur, composite, gray};

#[cfg(not(target_arch = "x86_64"))]
mod fallback {
    use crate::view::{View, ViewMut};
    pub fn gray(_src: &View, _dst: &mut ViewMut) {
        unreachable!("no vector kernels on this target")
    }
    pub fn composite(_bg: &View, _fg: &View, _dst: &mut ViewMut) {
        unreachable!("no vector kernels on this target")
    }
    pub fn blur(_src: &View, _tmp: &mut [u16], _dst: &mut ViewMut) {
        unreachable!("no vector kernels on this target")
    }
}

#[cfg(target_arch = "x86_64")]
mod sse2 {
    use crate::kernels::{clampi, GRAY_B, GRAY_G, GRAY_R};
    use crate::view::{View, ViewMut};
    use core::arch::x86_64::*;

    /// 4 pixels per iteration in 32-bit lanes; 16-bit multiplies are exact
    /// because every channel is below 256 and every product below 65536.
    pub fn gray(src: &View, dst: &mut ViewMut) {
        let w = src.width;
        for y in 0..src.height {
            let s = src.row(y);
            let d = dst.row_mut(y);
            let mut x = 0;
            unsafe {
                let m8 = _mm_set1_epi32(0xff);
                let ma = _mm_set1_epi32(0xff00_0000u32 as i32);
                let cr = _mm_set1_epi32(GRAY_R as i32);
                let cg = _mm_set1_epi32(GRAY_G as i32);
                let cb = _mm_set1_epi32(GRAY_B as i32);
                let rnd = _mm_set1_epi32(128);
                while x + 4 <= w {
                    let v = _mm_loadu_si128(s.as_ptr().add(4 * x) as *const __m128i);
                    let r = _mm_and_si128(v, m8);
                    let g = _mm_and_si128(_mm_srli_epi32(v, 8), m8);
                    let b = _mm_and_si128(_mm_srli_epi32(v, 16), m8);
                    let mut l = _mm_add_epi32(
                        _mm_add_epi32(_mm_mullo_epi16(r, cr), _mm_mullo_epi16(g, cg)),
                        _mm_add_epi32(_mm_mullo_epi16(b, cb), rnd),
                    );
                    l = _mm_srli_epi32(l, 8);
                    let mut o = _mm_or_si128(_mm_or_si128(l, _mm_slli_epi32(l, 8)), _mm_slli_epi32(l, 16));
                    o = _mm_or_si128(o, _mm_and_si128(v, ma));
                    _mm_storeu_si128(d.as_mut_ptr().add(4 * x) as *mut __m128i, o);
                    x += 4;
                }
            }
            while x < w {
                let l = ((GRAY_R * s[4 * x] as u32 + GRAY_G * s[4 * x + 1] as u32 + GRAY_B * s[4 * x + 2] as u32
                    + 128)
                    >> 8) as u8;
                d[4 * x] = l;
                d[4 * x + 1] = l;
                d[4 * x + 2] = l;
                d[4 * x + 3] = s[4 * x + 3];
                x += 1;
            }
        }
    }

    /// t = fg*a + bg*(255-a) <= 65025 in 16-bit lanes; floor((t+127)/255)
    /// equals (u + (u >> 8)) >> 8 with u = t + 128 for every t in 0..65025
    /// (checked exhaustively by tests/test_identities.py).
    #[inline(always)]
    unsafe fn comp2(f8: __m128i, b8: __m128i, z: __m128i) -> __m128i {
        unsafe {
            let f = _mm_unpacklo_epi8(f8, z);
            let b = _mm_unpacklo_epi8(b8, z);
            let a = _mm_shufflehi_epi16(_mm_shufflelo_epi16(f, 0xff), 0xff);
            let na = _mm_sub_epi16(_mm_set1_epi16(255), a);
            let t = _mm_add_epi16(_mm_mullo_epi16(f, a), _mm_mullo_epi16(b, na));
            let u = _mm_add_epi16(t, _mm_set1_epi16(128));
            _mm_srli_epi16(_mm_add_epi16(u, _mm_srli_epi16(u, 8)), 8)
        }
    }

    pub fn composite(bg: &View, fg: &View, dst: &mut ViewMut) {
        let w = bg.width;
        for y in 0..bg.height {
            let b = bg.row(y);
            let f = fg.row(y);
            let d = dst.row_mut(y);
            let mut x = 0;
            unsafe {
                let z = _mm_setzero_si128();
                let ma = _mm_set1_epi32(0xff00_0000u32 as i32);
                while x + 4 <= w {
                    let fv = _mm_loadu_si128(f.as_ptr().add(4 * x) as *const __m128i);
                    let bv = _mm_loadu_si128(b.as_ptr().add(4 * x) as *const __m128i);
                    let lo = comp2(fv, bv, z);
                    let hi = comp2(_mm_srli_si128(fv, 8), _mm_srli_si128(bv, 8), z);
                    let o = _mm_or_si128(_mm_packus_epi16(lo, hi), ma);
                    _mm_storeu_si128(d.as_mut_ptr().add(4 * x) as *mut __m128i, o);
                    x += 4;
                }
            }
            while x < w {
                let a = f[4 * x + 3] as u32;
                let na = 255 - a;
                for c in 0..3 {
                    d[4 * x + c] = ((f[4 * x + c] as u32 * a + b[4 * x + c] as u32 * na + 127) / 255) as u8;
                }
                d[4 * x + 3] = 255;
                x += 1;
            }
        }
    }

    #[inline(always)]
    fn scalar_h(s: &[u8], w: usize, x: usize, t: &mut [u16]) {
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

    /// a + e + 4(b + d) + 4c + 2c in 16-bit lanes.
    #[inline(always)]
    unsafe fn hsum(a: __m128i, b: __m128i, c: __m128i, d: __m128i, e: __m128i) -> __m128i {
        unsafe {
            let r = _mm_add_epi16(_mm_add_epi16(a, e), _mm_slli_epi16(_mm_add_epi16(b, d), 2));
            _mm_add_epi16(r, _mm_add_epi16(_mm_slli_epi16(c, 2), _mm_slli_epi16(c, 1)))
        }
    }

    /// Horizontal: columns 0 and 1 scalar, then 4 interior pixels per step
    /// while x + 6 <= w (16-byte loads at byte offsets -8, -4, 0, +4, +8,
    /// widened to two 8-lane halves), then scalar clamped columns.
    /// Vertical: 16 bytes per step; every sum fits 16-bit lanes
    /// (<= 65280 + 128).
    pub fn blur(src: &View, tmp: &mut [u16], dst: &mut ViewMut) {
        let w = src.width;
        let h = src.height;
        let n = w * 4;
        for y in 0..h {
            let s = src.row(y);
            let t = &mut tmp[y * n..(y + 1) * n];
            let mut x = 0;
            while x < w && x < 2 {
                scalar_h(s, w, x, t);
                x += 1;
            }
            unsafe {
                let z = _mm_setzero_si128();
                while x + 6 <= w {
                    let p = s.as_ptr().add(4 * x);
                    let va = _mm_loadu_si128(p.sub(8) as *const __m128i);
                    let vb = _mm_loadu_si128(p.sub(4) as *const __m128i);
                    let vc = _mm_loadu_si128(p as *const __m128i);
                    let vd = _mm_loadu_si128(p.add(4) as *const __m128i);
                    let ve = _mm_loadu_si128(p.add(8) as *const __m128i);
                    let lo = hsum(
                        _mm_unpacklo_epi8(va, z),
                        _mm_unpacklo_epi8(vb, z),
                        _mm_unpacklo_epi8(vc, z),
                        _mm_unpacklo_epi8(vd, z),
                        _mm_unpacklo_epi8(ve, z),
                    );
                    let hi = hsum(
                        _mm_unpackhi_epi8(va, z),
                        _mm_unpackhi_epi8(vb, z),
                        _mm_unpackhi_epi8(vc, z),
                        _mm_unpackhi_epi8(vd, z),
                        _mm_unpackhi_epi8(ve, z),
                    );
                    let q = t.as_mut_ptr().add(4 * x);
                    _mm_storeu_si128(q as *mut __m128i, lo);
                    _mm_storeu_si128(q.add(8) as *mut __m128i, hi);
                    x += 4;
                }
            }
            while x < w {
                scalar_h(s, w, x, t);
                x += 1;
            }
        }
        for y in 0..h {
            let r0 = &tmp[clampi(y as i64 - 2, h) * n..][..n];
            let r1 = &tmp[clampi(y as i64 - 1, h) * n..][..n];
            let r2 = &tmp[y * n..][..n];
            let r3 = &tmp[clampi(y as i64 + 1, h) * n..][..n];
            let r4 = &tmp[clampi(y as i64 + 2, h) * n..][..n];
            let d = dst.row_mut(y);
            let mut i = 0;
            unsafe {
                let rnd = _mm_set1_epi16(128);
                while i + 16 <= n {
                    let mut o = [_mm_setzero_si128(); 2];
                    for (k, ok) in o.iter_mut().enumerate() {
                        let j = i + 8 * k;
                        let a = _mm_loadu_si128(r0.as_ptr().add(j) as *const __m128i);
                        let b = _mm_loadu_si128(r1.as_ptr().add(j) as *const __m128i);
                        let c = _mm_loadu_si128(r2.as_ptr().add(j) as *const __m128i);
                        let e = _mm_loadu_si128(r3.as_ptr().add(j) as *const __m128i);
                        let f = _mm_loadu_si128(r4.as_ptr().add(j) as *const __m128i);
                        *ok = _mm_srli_epi16(_mm_add_epi16(hsum(a, b, c, e, f), rnd), 8);
                    }
                    _mm_storeu_si128(d.as_mut_ptr().add(i) as *mut __m128i, _mm_packus_epi16(o[0], o[1]));
                    i += 16;
                }
            }
            while i < n {
                let s = r0[i] as u32 + 4 * r1[i] as u32 + 6 * r2[i] as u32 + 4 * r3[i] as u32 + r4[i] as u32;
                d[i] = ((s + 128) >> 8) as u8;
                i += 1;
            }
        }
    }
}
