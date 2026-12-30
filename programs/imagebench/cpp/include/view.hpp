// Shared image views (spec/m1.md): interleaved RGBA8, `stride` bytes per row.
#pragma once

#include <cstddef>
#include <cstdint>
#include <span>

namespace imgb {

inline constexpr std::uint32_t MaxDim = 16384;
inline constexpr std::uint64_t MaxArea = 64'000'000;

// Luma coefficients shared by the portable and vector kernels (spec/m1.md).
inline constexpr std::uint32_t GrayR = 77;
inline constexpr std::uint32_t GrayG = 150;
inline constexpr std::uint32_t GrayB = 29;

/// A view of pixels that somebody else owns. `Byte` is `std::uint8_t` or its const version.
template <typename Byte>
struct BasicView {
    Byte* data = nullptr;
    std::uint32_t width = 0;
    std::uint32_t height = 0;
    std::size_t stride = 0;

    std::size_t rowBytes() const { return std::size_t{width} * 4; }
    bool isContiguous() const { return stride == rowBytes(); }
    std::span<Byte> row(std::uint32_t y) const { return {data + y * stride, rowBytes()}; }

    operator BasicView<const Byte>() const { return {data, width, height, stride}; }
};

using View = BasicView<const std::uint8_t>;
using MutView = BasicView<std::uint8_t>;

/// One resize tap pair for an output coordinate (spec/m2.md).
struct AxisTap {
    std::uint32_t i0, i1, w0, w1;
};

}  // namespace imgb
