// Portable kernels (spec/m2.md section 2): ordinary loops, one worker.
#include "kernels.hpp"

#include <algorithm>

namespace imgb::portable {

void gray(View src, MutView dst) {
    for (std::uint32_t y = 0; y < src.height; y++) {
        const auto s = src.row(y);
        const auto d = dst.row(y);
        for (std::size_t p = 0; p < s.size(); p += 4) {
            const std::uint8_t v = luma(s[p], s[p + 1], s[p + 2]);
            d[p] = v;
            d[p + 1] = v;
            d[p + 2] = v;
            d[p + 3] = s[p + 3];
        }
    }
}

void composite(View background, View overlay, MutView dst) {
    for (std::uint32_t y = 0; y < background.height; y++) {
        const auto b = background.row(y);
        const auto f = overlay.row(y);
        const auto d = dst.row(y);
        for (std::size_t p = 0; p < b.size(); p += 4) {
            const std::uint32_t a = f[p + 3], rest = 255 - a;
            const auto mix = [&](std::size_t i) { return static_cast<std::uint8_t>((f[i] * a + b[i] * rest + 127) / 255); };
            d[p] = mix(p);
            d[p + 1] = mix(p + 1);
            d[p + 2] = mix(p + 2);
            d[p + 3] = 255;
        }
    }
}

void blur(View src, std::span<std::uint16_t> sums, MutView dst) {
    const std::uint32_t w = src.width, h = src.height;
    const std::size_t rowb = src.rowBytes();
    for (std::uint32_t y = 0; y < h; y++) {
        const auto s = src.row(y);
        const auto t = sums.subspan(y * rowb, rowb);
        for (std::uint32_t x = 0; x < w; x++) {
            const auto at = [&](int step) { return std::size_t{4} * clampIndex(std::int64_t{x} + step, w); };
            const std::size_t p0 = at(-2), p1 = at(-1), p2 = at(0), p3 = at(1), p4 = at(2);
            for (std::size_t c = 0; c < 4; c++)
                t[p2 + c] = static_cast<std::uint16_t>(s[p0 + c] + 4 * s[p1 + c] + 6 * s[p2 + c] + 4 * s[p3 + c] + s[p4 + c]);
        }
    }
    for (std::uint32_t y = 0; y < h; y++) {
        const auto row = [&](int step) { return std::span<const std::uint16_t>(sums).subspan(clampIndex(std::int64_t{y} + step, h) * rowb, rowb); };
        const auto r0 = row(-2), r1 = row(-1), r2 = row(0), r3 = row(1), r4 = row(2);
        const auto d = dst.row(y);
        for (std::size_t i = 0; i < rowb; i++) {
            const std::uint32_t s = r0[i] + 4u * r1[i] + 6u * r2[i] + 4u * r3[i] + r4[i];
            d[i] = static_cast<std::uint8_t>((s + 128) >> 8);
        }
    }
}

void histogram(View src, Histogram& counts) {
    counts.fill(0);
    for (std::uint32_t y = 0; y < src.height; y++) {
        const auto s = src.row(y);
        for (std::size_t p = 0; p < s.size(); p += 4) counts[luma(s[p], s[p + 1], s[p + 2])]++;
    }
}

void copy(View src, MutView dst) {
    for (std::uint32_t y = 0; y < src.height; y++) {
        const auto s = src.row(y);
        const auto d = dst.row(y);
        for (std::size_t i = 0; i < s.size(); i++) d[i] = s[i];
    }
}

static std::int64_t floorDiv(std::int64_t a, std::int64_t b) {
    const std::int64_t q = a / b;
    return a % b != 0 && (a < 0) != (b < 0) ? q - 1 : q;
}

void resizeTable(std::uint32_t from, std::uint32_t to, std::span<AxisTap> taps) {
    const std::int64_t s = from, d = to, last = (s - 1) * 256;
    for (std::int64_t i = 0; i < d; i++) {
        const std::int64_t q = std::clamp<std::int64_t>(floorDiv(((2 * i + 1) * s - d) * 256, 2 * d), 0, last);
        const auto i0 = static_cast<std::uint32_t>(q / 256), w1 = static_cast<std::uint32_t>(q % 256);
        taps[static_cast<std::size_t>(i)] = {i0, std::min(i0 + 1, from - 1), 256 - w1, w1};
    }
}

void resize(View src, std::span<const AxisTap> xs, std::span<const AxisTap> ys, MutView dst) {
    for (std::uint32_t y = 0; y < dst.height; y++) {
        const AxisTap& v = ys[y];
        const auto s0 = src.row(v.i0);
        const auto s1 = src.row(v.i1);
        const auto d = dst.row(y);
        for (std::size_t x = 0; x < dst.width; x++) {
            const AxisTap& t = xs[x];
            const std::size_t a = std::size_t{4} * t.i0, b = std::size_t{4} * t.i1;
            const std::uint32_t w00 = v.w0 * t.w0, w01 = v.w0 * t.w1, w10 = v.w1 * t.w0, w11 = v.w1 * t.w1;
            for (std::size_t c = 0; c < 4; c++) {
                const std::uint32_t sum = w00 * s0[a + c] + w01 * s0[b + c] + w10 * s1[a + c] + w11 * s1[b + c];
                d[4 * x + c] = static_cast<std::uint8_t>((sum + 32768) >> 16);
            }
        }
    }
}

void transpose(View src, MutView dst) {
    for (std::uint32_t y = 0; y < src.height; y++) {
        const auto s = src.row(y);
        for (std::uint32_t x = 0; x < src.width; x++) {
            const auto from = s.subspan(std::size_t{4} * x, 4);
            const auto to = dst.row(x).subspan(std::size_t{4} * y, 4);
            for (std::size_t c = 0; c < 4; c++) to[c] = from[c];
        }
    }
}

}  // namespace imgb::portable
