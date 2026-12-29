/* Vector kernels (spec/m3.md): SSE2 intrinsics, 128-bit, x86-64 baseline.
 * Compiled only when the driver defines __SSE2__ and provides <emmintrin.h>
 * (Clang does; silk cc 733 provides neither, so its builds report vector
 * runs as unsupported). Tails use the scalar formulas. */
#include "imgb.h"

#if defined(__SSE2__)
#include <emmintrin.h>
#include <string.h>

const char *v_kernel_name(const char *op) {
    if (!strcmp(op, "gray") || !strcmp(op, "composite") || !strcmp(op, "blur") || !strcmp(op, "pipeline"))
        return "sse2-128";
    return NULL;
}

/* 4 pixels per iteration in 32-bit lanes; 16-bit multiplies are exact
 * because every channel is below 256 and every product below 65536. */
void v_gray(const ImgView *src, const ImgView *dst) {
    const __m128i m8 = _mm_set1_epi32(0xff), ma = _mm_set1_epi32((int)0xff000000u);
    const __m128i cr = _mm_set1_epi32((int)GRAY_R), cg = _mm_set1_epi32((int)GRAY_G), cb = _mm_set1_epi32((int)GRAY_B);
    const __m128i rnd = _mm_set1_epi32(128);
    uint32_t w = src->width;
    for (uint32_t y = 0; y < src->height; y++) {
        const uint8_t *s = img_row(src, y);
        uint8_t *d = img_row(dst, y);
        uint32_t x = 0;
        for (; x + 4 <= w; x += 4) {
            __m128i v = _mm_loadu_si128((const __m128i *)(s + 4 * x));
            __m128i r = _mm_and_si128(v, m8);
            __m128i g = _mm_and_si128(_mm_srli_epi32(v, 8), m8);
            __m128i b = _mm_and_si128(_mm_srli_epi32(v, 16), m8);
            __m128i l = _mm_add_epi32(_mm_add_epi32(_mm_mullo_epi16(r, cr), _mm_mullo_epi16(g, cg)),
                                      _mm_add_epi32(_mm_mullo_epi16(b, cb), rnd));
            l = _mm_srli_epi32(l, 8);
            __m128i o = _mm_or_si128(_mm_or_si128(l, _mm_slli_epi32(l, 8)), _mm_slli_epi32(l, 16));
            o = _mm_or_si128(o, _mm_and_si128(v, ma));
            _mm_storeu_si128((__m128i *)(d + 4 * x), o);
        }
        for (; x < w; x++) {
            uint8_t l = (uint8_t)((GRAY_R * s[4 * x] + GRAY_G * s[4 * x + 1] + GRAY_B * s[4 * x + 2] + 128u) >> 8);
            d[4 * x] = l;
            d[4 * x + 1] = l;
            d[4 * x + 2] = l;
            d[4 * x + 3] = s[4 * x + 3];
        }
    }
}

/* t = fg*a + bg*(255-a) <= 65025 in 16-bit lanes; floor((t+127)/255) equals
 * (u + (u >> 8)) >> 8 with u = t + 128 for every t in 0..65025 (checked
 * exhaustively by tests/test_identities.py). */
static inline __m128i comp2(__m128i f8, __m128i b8, __m128i z) {
    __m128i f = _mm_unpacklo_epi8(f8, z), b = _mm_unpacklo_epi8(b8, z);
    __m128i a = _mm_shufflehi_epi16(_mm_shufflelo_epi16(f, 0xff), 0xff);
    __m128i na = _mm_sub_epi16(_mm_set1_epi16(255), a);
    __m128i t = _mm_add_epi16(_mm_mullo_epi16(f, a), _mm_mullo_epi16(b, na));
    __m128i u = _mm_add_epi16(t, _mm_set1_epi16(128));
    return _mm_srli_epi16(_mm_add_epi16(u, _mm_srli_epi16(u, 8)), 8);
}

void v_composite(const ImgView *bg, const ImgView *fg, const ImgView *dst) {
    const __m128i z = _mm_setzero_si128(), ma = _mm_set1_epi32((int)0xff000000u);
    uint32_t w = bg->width;
    for (uint32_t y = 0; y < bg->height; y++) {
        const uint8_t *b = img_row(bg, y), *f = img_row(fg, y);
        uint8_t *d = img_row(dst, y);
        uint32_t x = 0;
        for (; x + 4 <= w; x += 4) {
            __m128i fv = _mm_loadu_si128((const __m128i *)(f + 4 * x));
            __m128i bv = _mm_loadu_si128((const __m128i *)(b + 4 * x));
            __m128i lo = comp2(fv, bv, z);
            __m128i hi = comp2(_mm_srli_si128(fv, 8), _mm_srli_si128(bv, 8), z);
            __m128i o = _mm_or_si128(_mm_packus_epi16(lo, hi), ma);
            _mm_storeu_si128((__m128i *)(d + 4 * x), o);
        }
        for (; x < w; x++) {
            uint32_t a = f[4 * x + 3], na = 255u - a;
            for (int c = 0; c < 3; c++) d[4 * x + c] = (uint8_t)((f[4 * x + c] * a + b[4 * x + c] * na + 127u) / 255u);
            d[4 * x + 3] = 255u;
        }
    }
}

static inline uint32_t clampu(int64_t v, uint32_t n) {
    return v < 0 ? 0u : (v >= (int64_t)n ? n - 1u : (uint32_t)v);
}

static inline void scalar_h(const uint8_t *s, uint32_t w, uint32_t x, uint16_t *t) {
    uint32_t x0 = clampu((int64_t)x - 2, w), x1 = clampu((int64_t)x - 1, w);
    uint32_t x3 = clampu((int64_t)x + 1, w), x4 = clampu((int64_t)x + 2, w);
    for (uint32_t c = 0; c < 4; c++)
        t[4 * x + c] = (uint16_t)(s[4 * x0 + c] + 4u * s[4 * x1 + c] + 6u * s[4 * x + c] + 4u * s[4 * x3 + c] +
                                  s[4 * x4 + c]);
}

static inline __m128i hsum(__m128i a, __m128i b, __m128i c, __m128i d, __m128i e) {
    __m128i r = _mm_add_epi16(_mm_add_epi16(a, e), _mm_slli_epi16(_mm_add_epi16(b, d), 2));
    return _mm_add_epi16(r, _mm_add_epi16(_mm_slli_epi16(c, 2), _mm_slli_epi16(c, 1)));
}

/* Horizontal: columns 0 and 1 scalar, then 4 interior pixels per step while
 * x + 6 <= w (16-byte loads at byte offsets -8, -4, 0, +4, +8, widened to two
 * 8-lane halves), then scalar clamped columns. Vertical: 16 bytes per step;
 * every sum fits 16-bit lanes (<= 65280 + 128). */
void v_blur(const ImgView *src, uint16_t *tmp, const ImgView *dst) {
    const __m128i z = _mm_setzero_si128(), rnd = _mm_set1_epi16(128);
    uint32_t w = src->width, h = src->height;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *s = img_row(src, y);
        uint16_t *t = tmp + (size_t)y * w * 4u;
        uint32_t x = 0;
        for (; x < w && x < 2; x++) scalar_h(s, w, x, t);
        for (; x + 6 <= w; x += 4) {
            const uint8_t *p = s + 4 * x;
            __m128i va = _mm_loadu_si128((const __m128i *)(p - 8)), vb = _mm_loadu_si128((const __m128i *)(p - 4));
            __m128i vc = _mm_loadu_si128((const __m128i *)p), vd = _mm_loadu_si128((const __m128i *)(p + 4));
            __m128i ve = _mm_loadu_si128((const __m128i *)(p + 8));
            __m128i lo = hsum(_mm_unpacklo_epi8(va, z), _mm_unpacklo_epi8(vb, z), _mm_unpacklo_epi8(vc, z),
                              _mm_unpacklo_epi8(vd, z), _mm_unpacklo_epi8(ve, z));
            __m128i hi = hsum(_mm_unpackhi_epi8(va, z), _mm_unpackhi_epi8(vb, z), _mm_unpackhi_epi8(vc, z),
                              _mm_unpackhi_epi8(vd, z), _mm_unpackhi_epi8(ve, z));
            _mm_storeu_si128((__m128i *)(t + 4 * x), lo);
            _mm_storeu_si128((__m128i *)(t + 4 * x + 8), hi);
        }
        for (; x < w; x++) scalar_h(s, w, x, t);
    }
    size_t n = (size_t)w * 4u;
    for (uint32_t y = 0; y < h; y++) {
        const uint16_t *r0 = tmp + (size_t)clampu((int64_t)y - 2, h) * n;
        const uint16_t *r1 = tmp + (size_t)clampu((int64_t)y - 1, h) * n;
        const uint16_t *r2 = tmp + (size_t)y * n;
        const uint16_t *r3 = tmp + (size_t)clampu((int64_t)y + 1, h) * n;
        const uint16_t *r4 = tmp + (size_t)clampu((int64_t)y + 2, h) * n;
        uint8_t *d = img_row(dst, y);
        size_t i = 0;
        for (; i + 16 <= n; i += 16) {
            __m128i o[2];
            for (int k = 0; k < 2; k++) {
                size_t j = i + 8 * (size_t)k;
                __m128i a = _mm_loadu_si128((const __m128i *)(r0 + j)), b = _mm_loadu_si128((const __m128i *)(r1 + j));
                __m128i c = _mm_loadu_si128((const __m128i *)(r2 + j)), e = _mm_loadu_si128((const __m128i *)(r3 + j));
                __m128i f = _mm_loadu_si128((const __m128i *)(r4 + j));
                o[k] = _mm_srli_epi16(_mm_add_epi16(hsum(a, b, c, e, f), rnd), 8);
            }
            _mm_storeu_si128((__m128i *)(d + i), _mm_packus_epi16(o[0], o[1]));
        }
        for (; i < n; i++) {
            uint32_t s = (uint32_t)r0[i] + 4u * r1[i] + 6u * r2[i] + 4u * r3[i] + r4[i];
            d[i] = (uint8_t)((s + 128u) >> 8);
        }
    }
}

#else

const char *v_kernel_name(const char *op) {
    (void)op;
    return 0;
}
void v_gray(const ImgView *src, const ImgView *dst) { (void)src; (void)dst; }
void v_composite(const ImgView *bg, const ImgView *fg, const ImgView *dst) { (void)bg; (void)fg; (void)dst; }
void v_blur(const ImgView *src, uint16_t *tmp, const ImgView *dst) { (void)src; (void)tmp; (void)dst; }

#endif
