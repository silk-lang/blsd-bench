// The image operations. `portable` has ordinary loops only; `vector` has SSE2 versions of some.
#pragma once

#include <array>
#include <span>
#include <string_view>

#include "view.hpp"

namespace imgb {

using Histogram = std::array<std::uint32_t, 256>;

constexpr std::uint8_t luma(std::uint32_t r, std::uint32_t g, std::uint32_t b) {
    return static_cast<std::uint8_t>((GrayR * r + GrayG * g + GrayB * b + 128) >> 8);
}

/// The index `v`, moved to the nearest one of `0..n`.
constexpr std::uint32_t clampIndex(std::int64_t v, std::uint32_t n) {
    return v < 0 ? 0 : v >= std::int64_t{n} ? n - 1 : static_cast<std::uint32_t>(v);
}

namespace portable {
void gray(View src, MutView dst);
void composite(View background, View overlay, MutView dst);
/// `sums` has room for the horizontal sums of all channels of all pixels.
void blur(View src, std::span<std::uint16_t> sums, MutView dst);
void histogram(View src, Histogram& counts);
void copy(View src, MutView dst);
void resizeTable(std::uint32_t from, std::uint32_t to, std::span<AxisTap> taps);
void resize(View src, std::span<const AxisTap> xs, std::span<const AxisTap> ys, MutView dst);
void transpose(View src, MutView dst);
}  // namespace portable

namespace vector {
/// Empty when this build has no vector version of `op`.
std::string_view kernelName(std::string_view op);
void gray(View src, MutView dst);
void composite(View background, View overlay, MutView dst);
void blur(View src, std::span<std::uint16_t> sums, MutView dst);
}  // namespace vector

}  // namespace imgb
