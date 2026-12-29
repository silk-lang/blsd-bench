/* Portable kernels (spec/m2.md section 2): ordinary loops, one worker. */
#include "imgb.h"

static inline uint32_t luma(uint32_t r, uint32_t g, uint32_t b) {
    return (GRAY_R * r + GRAY_G * g + GRAY_B * b + 128u) >> 8;
}

void k_gray(const ImgView *src, const ImgView *dst) {
    for (uint32_t y = 0; y < src->height; y++) {
        const uint8_t *s = img_row(src, y);
        uint8_t *d = img_row(dst, y);
        for (uint32_t x = 0; x < src->width; x++) {
            uint8_t v = (uint8_t)luma(s[4 * x], s[4 * x + 1], s[4 * x + 2]);
            d[4 * x] = v;
            d[4 * x + 1] = v;
            d[4 * x + 2] = v;
            d[4 * x + 3] = s[4 * x + 3];
        }
    }
}

void k_composite(const ImgView *bg, const ImgView *fg, const ImgView *dst) {
    for (uint32_t y = 0; y < bg->height; y++) {
        const uint8_t *b = img_row(bg, y);
        const uint8_t *f = img_row(fg, y);
        uint8_t *d = img_row(dst, y);
        for (uint32_t x = 0; x < bg->width; x++) {
            uint32_t a = f[4 * x + 3], na = 255u - a;
            d[4 * x] = (uint8_t)((f[4 * x] * a + b[4 * x] * na + 127u) / 255u);
            d[4 * x + 1] = (uint8_t)((f[4 * x + 1] * a + b[4 * x + 1] * na + 127u) / 255u);
            d[4 * x + 2] = (uint8_t)((f[4 * x + 2] * a + b[4 * x + 2] * na + 127u) / 255u);
            d[4 * x + 3] = 255u;
        }
    }
}

static inline uint32_t clampi(int64_t v, uint32_t n) {
    return v < 0 ? 0u : (v >= (int64_t)n ? n - 1u : (uint32_t)v);
}

/* tmp: width*height*4 unsigned 16-bit horizontal sums, contiguous. */
void k_blur(const ImgView *src, uint16_t *tmp, const ImgView *dst) {
    uint32_t w = src->width, h = src->height;
    for (uint32_t y = 0; y < h; y++) {
        const uint8_t *s = img_row(src, y);
        uint16_t *t = tmp + (size_t)y * w * 4u;
        for (uint32_t x = 0; x < w; x++) {
            uint32_t x0 = clampi((int64_t)x - 2, w), x1 = clampi((int64_t)x - 1, w);
            uint32_t x3 = clampi((int64_t)x + 1, w), x4 = clampi((int64_t)x + 2, w);
            for (uint32_t c = 0; c < 4; c++) {
                t[4 * x + c] = (uint16_t)(s[4 * x0 + c] + 4u * s[4 * x1 + c] + 6u * s[4 * x + c] +
                                          4u * s[4 * x3 + c] + s[4 * x4 + c]);
            }
        }
    }
    for (uint32_t y = 0; y < h; y++) {
        const uint16_t *r0 = tmp + (size_t)clampi((int64_t)y - 2, h) * w * 4u;
        const uint16_t *r1 = tmp + (size_t)clampi((int64_t)y - 1, h) * w * 4u;
        const uint16_t *r2 = tmp + (size_t)y * w * 4u;
        const uint16_t *r3 = tmp + (size_t)clampi((int64_t)y + 1, h) * w * 4u;
        const uint16_t *r4 = tmp + (size_t)clampi((int64_t)y + 2, h) * w * 4u;
        uint8_t *d = img_row(dst, y);
        for (uint32_t i = 0; i < w * 4u; i++) {
            uint32_t s = (uint32_t)r0[i] + 4u * r1[i] + 6u * r2[i] + 4u * r3[i] + r4[i];
            d[i] = (uint8_t)((s + 128u) >> 8);
        }
    }
}

void k_histogram(const ImgView *src, uint32_t counts[256]) {
    for (int i = 0; i < 256; i++) counts[i] = 0;
    for (uint32_t y = 0; y < src->height; y++) {
        const uint8_t *s = img_row(src, y);
        for (uint32_t x = 0; x < src->width; x++) counts[luma(s[4 * x], s[4 * x + 1], s[4 * x + 2])]++;
    }
}

void k_copy(const ImgView *src, const ImgView *dst) {
    for (uint32_t y = 0; y < src->height; y++) {
        const uint8_t *s = img_row(src, y);
        uint8_t *d = img_row(dst, y);
        for (uint32_t i = 0; i < src->width * 4u; i++) d[i] = s[i];
    }
}

static int64_t floor_div(int64_t a, int64_t b) {
    int64_t q = a / b;
    if ((a % b != 0) && ((a < 0) != (b < 0))) q--;
    return q;
}

void k_resize_table(uint32_t s, uint32_t d, AxisTap *t) {
    int64_t hi = ((int64_t)s - 1) * 256;
    for (uint32_t i = 0; i < d; i++) {
        int64_t q = floor_div(((2 * (int64_t)i + 1) * s - d) * 256, 2 * (int64_t)d);
        if (q < 0) q = 0;
        if (q > hi) q = hi;
        uint32_t i0 = (uint32_t)(q / 256);
        t[i].i0 = i0;
        t[i].i1 = i0 + 1 < s ? i0 + 1 : s - 1;
        t[i].w1 = (uint32_t)(q % 256);
        t[i].w0 = 256u - t[i].w1;
    }
}

void k_resize(const ImgView *src, const AxisTap *xt, const AxisTap *yt, const ImgView *dst) {
    for (uint32_t y = 0; y < dst->height; y++) {
        const uint8_t *s0 = img_row(src, yt[y].i0);
        const uint8_t *s1 = img_row(src, yt[y].i1);
        uint32_t wy0 = yt[y].w0, wy1 = yt[y].w1;
        uint8_t *d = img_row(dst, y);
        for (uint32_t x = 0; x < dst->width; x++) {
            uint32_t a = 4u * xt[x].i0, b = 4u * xt[x].i1;
            uint32_t w00 = wy0 * xt[x].w0, w01 = wy0 * xt[x].w1, w10 = wy1 * xt[x].w0, w11 = wy1 * xt[x].w1;
            for (uint32_t c = 0; c < 4; c++) {
                uint32_t sum = w00 * s0[a + c] + w01 * s0[b + c] + w10 * s1[a + c] + w11 * s1[b + c];
                d[4 * x + c] = (uint8_t)((sum + 32768u) >> 16);
            }
        }
    }
}

void k_transpose(const ImgView *src, const ImgView *dst) {
    for (uint32_t y = 0; y < src->height; y++) {
        const uint8_t *s = img_row(src, y);
        for (uint32_t x = 0; x < src->width; x++) {
            uint8_t *d = img_row(dst, x) + 4u * y;
            d[0] = s[4 * x];
            d[1] = s[4 * x + 1];
            d[2] = s[4 * x + 2];
            d[3] = s[4 * x + 3];
        }
    }
}
