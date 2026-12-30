#include "gameboy.hpp"

namespace gb {

namespace {

/// How bright the LCD of a CGB makes each level of a color.
constexpr std::array<u8, 32> curve{0,   6,   12,  20,  28,  36,  45,  56,  66,  76,  88,  100, 113, 125, 137, 149,
                                   161, 172, 182, 192, 202, 210, 218, 225, 232, 238, 243, 247, 250, 252, 254, 255};

constexpr u32 rgbOf(u16 color) {
    return (curve[color & 0x1F] << 16) | (curve[(color >> 5) & 0x1F] << 8) | curve[(color >> 10) & 0x1F];
}

}  // namespace

/// The colors of a DMG.
void GameBoy::setGreyPalette() {
    constexpr std::array<u32, 4> greys{0xFFFFFF, 0xAAAAAA, 0x555555, 0x000000};
    for (unsigned i = 0; i < 4; i++) backgroundColors[i] = objectColors[i] = objectColors[i + 4] = greys[i];
}

/// After one of the two bytes at that index changed.
void GameBoy::updatePalette(bool background, u8 index) {
    if (!isCgb()) return;
    const u8* data = paletteData(background);
    const u16 color = data[index & ~1] | (data[index | 1] << 8);
    (background ? backgroundColors : objectColors)[index / 2] = rgbOf(color);
}

}  // namespace gb
