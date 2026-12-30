// Vector kernels (spec/m3.md): SSE2, 128-bit, which every x86-64 has. Tails use the scalar formulas.
#include "kernels.hpp"

#if defined(__SSE2__)
#include <emmintrin.h>

namespace imgb::vector {
namespace {

__m128i load(const void* p) { return _mm_loadu_si128(static_cast<const __m128i*>(p)); }
void store(void* p, __m128i v) { _mm_storeu_si128(static_cast<__m128i*>(p), v); }

/// Sixteen bytes as two vectors of 16-bit numbers.
struct Wide {
    __m128i lo, hi;
};
Wide widen(__m128i v) {
    const __m128i zero = _mm_setzero_si128();
    return {_mm_unpacklo_epi8(v, zero), _mm_unpackhi_epi8(v, zero)};
}

/// a + 4b + 6c + 4d + e
__m128i binomial(__m128i a, __m128i b, __m128i c, __m128i d, __m128i e) {
    const __m128i outer = _mm_add_epi16(_mm_add_epi16(a, e), _mm_slli_epi16(_mm_add_epi16(b, d), 2));
    return _mm_add_epi16(outer, _mm_add_epi16(_mm_slli_epi16(c, 2), _mm_slli_epi16(c, 1)));
}

/// t = f*a + b*(255-a) is at most 65025, and floor((t+127)/255) equals (u + (u >> 8)) >> 8 with u = t + 128
/// for every such t.
__m128i blend(__m128i f, __m128i b) {
    const __m128i a = _mm_shufflehi_epi16(_mm_shufflelo_epi16(f, 0xff), 0xff);
    const __m128i rest = _mm_sub_epi16(_mm_set1_epi16(255), a);
    const __m128i t = _mm_add_epi16(_mm_mullo_epi16(f, a), _mm_mullo_epi16(b, rest));
    const __m128i u = _mm_add_epi16(t, _mm_set1_epi16(128));
    return _mm_srli_epi16(_mm_add_epi16(u, _mm_srli_epi16(u, 8)), 8);
}

/// The horizontal sums of the pixel `x` near an edge.
void edgeSums(std::span<const std::uint8_t> s, std::uint32_t w, std::uint32_t x, std::span<std::uint16_t> t) {
    const auto at = [&](int step) { return std::size_t{4} * clampIndex(std::int64_t{x} + step, w); };
    for (std::size_t c = 0; c < 4; c++)
        t[at(0) + c] = static_cast<std::uint16_t>(s[at(-2) + c] + 4 * s[at(-1) + c] + 6 * s[at(0) + c] + 4 * s[at(1) + c] + s[at(2) + c]);
}

}  // namespace

std::string_view kernelName(std::string_view op) {
    return op == "gray" || op == "composite" || op == "blur" || op == "pipeline" ? "sse2-128" : "";
}

// Four pixels at a time in 32-bit lanes. The 16-bit products are exact, because every channel is below 256
// and every product below 65536.
void gray(View src, MutView dst) {
    const __m128i low = _mm_set1_epi32(0xff), alpha = _mm_set1_epi32(static_cast<int>(0xff000000u));
    const __m128i cr = _mm_set1_epi32(GrayR), cg = _mm_set1_epi32(GrayG), cb = _mm_set1_epi32(GrayB);
    const __m128i half = _mm_set1_epi32(128);
    for (std::uint32_t y = 0; y < src.height; y++) {
        const auto s = src.row(y);
        const auto d = dst.row(y);
        std::size_t p = 0;
        for (; p + 16 <= s.size(); p += 16) {
            const __m128i v = load(&s[p]);
            const __m128i r = _mm_and_si128(v, low);
            const __m128i g = _mm_and_si128(_mm_srli_epi32(v, 8), low);
            const __m128i b = _mm_and_si128(_mm_srli_epi32(v, 16), low);
            const __m128i sum = _mm_add_epi32(_mm_add_epi32(_mm_mullo_epi16(r, cr), _mm_mullo_epi16(g, cg)),
                                              _mm_add_epi32(_mm_mullo_epi16(b, cb), half));
            const __m128i l = _mm_srli_epi32(sum, 8);
            const __m128i rgb = _mm_or_si128(_mm_or_si128(l, _mm_slli_epi32(l, 8)), _mm_slli_epi32(l, 16));
            store(&d[p], _mm_or_si128(rgb, _mm_and_si128(v, alpha)));
        }
        for (; p < s.size(); p += 4) {
            const std::uint8_t l = luma(s[p], s[p + 1], s[p + 2]);
            d[p] = l;
            d[p + 1] = l;
            d[p + 2] = l;
            d[p + 3] = s[p + 3];
        }
    }
}

void composite(View background, View overlay, MutView dst) {
    const __m128i alpha = _mm_set1_epi32(static_cast<int>(0xff000000u));
    for (std::uint32_t y = 0; y < background.height; y++) {
        const auto b = background.row(y);
        const auto f = overlay.row(y);
        const auto d = dst.row(y);
        std::size_t p = 0;
        for (; p + 16 <= b.size(); p += 16) {
            const Wide over = widen(load(&f[p])), under = widen(load(&b[p]));
            const __m128i mixed = _mm_packus_epi16(blend(over.lo, under.lo), blend(over.hi, under.hi));
            store(&d[p], _mm_or_si128(mixed, alpha));
        }
        for (; p < b.size(); p += 4) {
            const std::uint32_t a = f[p + 3], rest = 255 - a;
            for (std::size_t i = p; i < p + 3; i++) d[i] = static_cast<std::uint8_t>((f[i] * a + b[i] * rest + 127) / 255);
            d[p + 3] = 255;
        }
    }
}

// Horizontal: columns 0 and 1 alone, then four pixels per step while x + 6 <= w, then the last columns alone.
// Vertical: 16 bytes per step. Every sum fits 16 bits (at most 65280 + 128).
void blur(View src, std::span<std::uint16_t> sums, MutView dst) {
    const std::uint32_t w = src.width, h = src.height;
    const std::size_t rowb = src.rowBytes();
    for (std::uint32_t y = 0; y < h; y++) {
        const auto s = src.row(y);
        const auto t = sums.subspan(y * rowb, rowb);
        std::uint32_t x = 0;
        for (; x < w && x < 2; x++) edgeSums(s, w, x, t);
        for (; x + 6 <= w; x += 4) {
            const std::uint8_t* p = &s[std::size_t{4} * x];
            const Wide a = widen(load(p - 8)), b = widen(load(p - 4)), c = widen(load(p)), d = widen(load(p + 4)), e = widen(load(p + 8));
            store(&t[std::size_t{4} * x], binomial(a.lo, b.lo, c.lo, d.lo, e.lo));
            store(&t[std::size_t{4} * x + 8], binomial(a.hi, b.hi, c.hi, d.hi, e.hi));
        }
        for (; x < w; x++) edgeSums(s, w, x, t);
    }
    const __m128i half = _mm_set1_epi16(128);
    for (std::uint32_t y = 0; y < h; y++) {
        const auto row = [&](int step) { return sums.data() + clampIndex(std::int64_t{y} + step, h) * rowb; };
        const std::uint16_t *r0 = row(-2), *r1 = row(-1), *r2 = row(0), *r3 = row(1), *r4 = row(2);
        const auto d = dst.row(y);
        const auto eight = [&](std::size_t i) {
            const __m128i sum = binomial(load(r0 + i), load(r1 + i), load(r2 + i), load(r3 + i), load(r4 + i));
            return _mm_srli_epi16(_mm_add_epi16(sum, half), 8);
        };
        std::size_t i = 0;
        for (; i + 16 <= rowb; i += 16) store(&d[i], _mm_packus_epi16(eight(i), eight(i + 8)));
        for (; i < rowb; i++) {
            const std::uint32_t sum = r0[i] + 4u * r1[i] + 6u * r2[i] + 4u * r3[i] + r4[i];
            d[i] = static_cast<std::uint8_t>((sum + 128) >> 8);
        }
    }
}

}  // namespace imgb::vector

#else

namespace imgb::vector {

std::string_view kernelName(std::string_view) { return {}; }
void gray(View, MutView) {}
void composite(View, View, MutView) {}
void blur(View, std::span<std::uint16_t>, MutView) {}

}  // namespace imgb::vector

#endif
