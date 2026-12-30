// Short names for the integers a Game Boy works with.
#pragma once

#include <cstdint>

namespace gb {

using u8 = std::uint8_t;
using i8 = std::int8_t;
using u16 = std::uint16_t;
using i16 = std::int16_t;
using u32 = std::uint32_t;
using i32 = std::int32_t;
using u64 = std::uint64_t;

inline constexpr unsigned CpuFrequency = 0x400000;
inline constexpr int LineLength = 456;  // In T-cycles.
inline constexpr int Lines = 144;
inline constexpr int VirtualLines = 154;  // With those of the vertical blank.
inline constexpr int Width = 160;
inline constexpr int FrameLength = LineLength * VirtualLines;

}  // namespace gb
