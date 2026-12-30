// Draws a whole line at once, when nothing can change in the middle of it.
#include "gameboy.hpp"

namespace gb {

namespace {

constexpr u8 flip(u8 x) {
    x = (x & 0xF0) >> 4 | (x & 0x0F) << 4;
    x = (x & 0xCC) >> 2 | (x & 0x33) << 2;
    x = (x & 0xAA) >> 1 | (x & 0x55) << 1;
    return x;
}

/// Takes the leftmost pixel out of a row of a tile.
u8 shiftPixel(u8& lower, u8& upper) {
    const u8 color = (lower >> 7) | ((upper >> 7) << 1);
    lower <<= 1;
    upper <<= 1;
    return color;
}

}  // namespace

GameBoy::Tile GameBoy::tileOfLine(u8 tileX, u8 y, u16 map) const {
    const unsigned at = map + (tileX & 0x1F) + y / 8 * 32;
    const u8 attributes = isCgb() ? vram[0x2000 + at] : 0;
    const u16 address = tileDataAddress(vram[at], attributes, y);
    const u8 lower = vram[address];
    const u8 upper = vram[address + 1];
    if (attributes & 0x20) return {attributes, flip(lower), flip(upper)};
    return {attributes, lower, upper};
}

void GameBoy::renderLine() {
    // The objects first. There is room for those that are partly outside.
    std::array<Pixel, Width + 16> objects{};
    if (ioRegisters[io::LCDC] & lcdc::Objects) {
        while (visibleCount) {
            const unsigned index = visibleObjects[--visibleCount];
            const u8* object = &objectMemory[index * 4];
            const u8 x = object[1], flags = object[3];
            const u16 address = objectLineAddress(object[0], object[2], flags);
            u8 lower = vram[address];
            u8 upper = vram[address + 1];
            if (visibleCount == 0) dataForSelectGlitch = upper;
            if (flags & 0x20) {
                lower = flip(lower);
                upper = flip(upper);
            }
            if (x >= Width + 8) continue;

            const u8 palette = cgbMode ? flags & 7 : (flags >> 4) & 1;
            const u8 priority = priorityByIndex ? index : 0;
            for (unsigned i = 0; i < 8; i++) {
                Pixel& target = objects[x + i];
                const u8 color = shiftPixel(lower, upper);
                if (color && (!target.color || priority < target.priority)) {
                    target = {color, palette, priority, bool(flags & 0x80)};
                }
            }
        }
    }

    u32* const line = &screen[Width * currentLine];
    const auto objectColor = [this](const Pixel& pixel) {
        const u8 color =
            cgbMode ? pixel.color : (ioRegisters[io::OBP0 + pixel.palette] >> (pixel.color * 2)) & 3;
        return objectColors[pixel.palette * 4 + color];
    };

    const bool backgroundOn = ioRegisters[io::LCDC] & lcdc::Background;
    if (!cgbMode && !backgroundOn) {
        const u32 blank = backgroundColors[ioRegisters[io::BGP] & 3];
        for (int x = 0; x < Width; x++) {
            const Pixel& object = objects[x + 8];
            line[x] = object.color ? objectColor(object) : blank;
        }
        return;
    }

    // Then the background, or the window from where it begins.
    u8 tileX = ioRegisters[io::SCX] / 8;
    u8 y = currentLine + ioRegisters[io::SCY];
    u16 map = ioRegisters[io::LCDC] & lcdc::BackgroundMap ? 0x1C00 : 0x1800;
    bool checkWindow = wyTriggered && (ioRegisters[io::LCDC] & lcdc::Window);

    const unsigned hidden = ioRegisters[io::SCX] & 7;
    Tile tile = tileOfLine(tileX, y, map);
    tile.lower <<= hidden;
    tile.upper <<= hidden;
    unsigned left = 8 - hidden;

    for (int x = 0; x < Width; x++) {
        const bool windowBegins = checkWindow && ioRegisters[io::WX] == x + 7;
        if (windowBegins) {
            checkWindow = false;
            map = ioRegisters[io::LCDC] & lcdc::WindowMap ? 0x1C00 : 0x1800;
            tileX = 0;
            y = ++windowY;
        } else if (left == 0) {
            tileX++;
        }
        if (windowBegins || left == 0) {
            tile = tileOfLine(tileX, y, map);
            left = 8;
            if (x >= Width - 8) fetcherState = (Width - x) & 7;
        }
        left--;

        u8 color = shiftPixel(tile.lower, tile.upper);
        const Pixel& object = objects[x + 8];
        if (object.color && (color == 0 || !(object.background || (tile.attributes & 0x80)) || !backgroundOn)) {
            line[x] = objectColor(object);
        } else {
            if (!cgbMode) color = (ioRegisters[io::BGP] >> (color * 2)) & 3;
            line[x] = backgroundColors[(tile.attributes & 7) * 4 + color];
        }
    }

    // The fetcher is a tile ahead.
    const Tile next = tileOfLine(tileX + 1, y, map);
    currentTileData = {next.lower, next.upper};
}

}  // namespace gb
