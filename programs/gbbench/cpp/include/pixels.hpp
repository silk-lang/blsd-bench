// The queues between the tile fetcher and the LCD.
#pragma once

#include <array>

#include "types.hpp"

namespace gb {

struct Pixel {
    u8 color = 0;             // 0-3
    u8 palette = 0;           // 0-7 (CGB); 0-1 in DMG (or just 0 for the background)
    u8 priority = 0;          // Of an object: 0 in DMG, OAM index in CGB
    bool background = false;  // The background priority bit
};

/// Eight pixels at most.
class PixelQueue {
public:
    unsigned size() const { return count; }
    void clear() { first = count = 0; }
    Pixel pop() {
        const Pixel pixel = pixels[first];
        first = (first + 1) & Mask;
        count--;
        return pixel;
    }
    /// Fills the empty queue with a row of a tile.
    void pushRow(u8 lower, u8 upper, u8 palette, bool background, bool flipped);
    /// Puts a row of an object over the pixels that are there.
    void overlayRow(u8 lower, u8 upper, u8 palette, bool background, u8 priority, bool flipped);
    /// Makes one empty pixel the only one.
    void restartWithEmptyPixel();

private:
    static constexpr u8 Mask = 7;
    std::array<Pixel, 8> pixels{};
    u8 first = 0;
    u8 count = 0;
};

/// What the tile fetcher does next. VRAM reads take 2 T-cycles: the address is determined in the first one, and the
/// read actually completes in the second.
namespace fetch {
enum : u8 { TileT1, TileT2, LowerT1, LowerT2, UpperT1, UpperT2, Push };
}

}  // namespace gb
