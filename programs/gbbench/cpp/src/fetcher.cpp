// The pixel pipeline: the fetcher reads tiles and objects from VRAM into queues, and the queues are mixed into pixels.
#include "gameboy.hpp"

#include <algorithm>

namespace gb {

void PixelQueue::pushRow(u8 lower, u8 upper, u8 palette, bool background, bool flipped) {
    for (unsigned i = 0; i < 8; i++) {
        const unsigned bit = flipped ? i : 7 - i;
        const u8 color = ((lower >> bit) & 1) | (((upper >> bit) & 1) << 1);
        pixels[i] = {color, palette, 0, background};
    }
    first = 0;
    count = 8;
}

void PixelQueue::overlayRow(u8 lower, u8 upper, u8 palette, bool background, u8 priority, bool flipped) {
    while (count < pixels.size()) pixels[(first + count++) & Mask] = {};
    for (unsigned i = 0; i < 8; i++) {
        const unsigned bit = flipped ? i : 7 - i;
        const u8 color = ((lower >> bit) & 1) | (((upper >> bit) & 1) << 1);
        Pixel& target = pixels[(first + i) & Mask];
        if (color != 0 && (target.color == 0 || target.priority > priority)) {
            target = {color, palette, priority, background};
        }
    }
}

void PixelQueue::restartWithEmptyPixel() {
    first = (first - 1) & Mask;
    pixels[first] = {};
    count = 1;
}

// Objects.

u8 GameBoy::readOamForObjects(u8 address) {
    if (oamPpuBlocked) [[unlikely]] return 0xFF;
    if (dmaCurrentDest <= 0xA0 && dmaCurrentDest > 0) [[unlikely]] {
        // TODO: what happens in the last and first M cycles?
        if (hdmaInProgress) return readOam((hdmaCurrentSrc & ~1) | (address & 1));
        if (dmaCurrentDest != 0xA0) return objectMemory[(dmaCurrentDest & ~1) | (address & 1)];
    }
    return objectMemory[address];
}

void GameBoy::addObject(unsigned index) {
    const bool sleeping = halted || stopped;
    if (!dmaActive() || sleeping) [[likely]] {
        mode2YBus = readOamForObjects(index * 4);
        mode2XBus = readOamForObjects(index * 4 + 1);
    }

    if (visibleCount == 10) [[unlikely]] return;

    /* TODO: It appears that DMA blocks PPU access to OAM, but it needs verification.
       Pre-CGB: Unit specific behavior, some units read FFs, some units read using several different corruption
                pattterns. For simplicity, we emulate FFs. */
    if (dmaActive() && sleeping && !isCgb()) [[unlikely]] return;

    if (oamPpuBlocked) [[unlikely]] return;

    const int height = ioRegisters[io::LCDC] & lcdc::TallObjects ? 16 : 8;
    const int y = mode2YBus - 16;
    if (y > currentLine || y + height <= currentLine) return;

    // This reverse sorts the visible objects by location and priority
    unsigned at = 0;
    while (at < visibleCount && objectsX[at] > mode2XBus) at++;
    const auto insert = [&](auto& list, u8 value) {
        std::copy_backward(list.begin() + at, list.begin() + visibleCount, list.begin() + visibleCount + 1);
        list[at] = value;
    };
    insert(visibleObjects, index);
    insert(objectsX, mode2XBus);
    insert(objectsY, mode2YBus);
    visibleCount++;
}

/// In VRAM, of the row of the object that is on the current line.
u16 GameBoy::objectLineAddress(u8 y, u8 tile, u8 flags) const {
    const bool tall = ioRegisters[io::LCDC] & lcdc::TallObjects;  // Todo: Which T-cycle actually reads this?
    const u8 last = tall ? 0xF : 7;
    u8 row = (currentLine - y) & last;
    if (flags & 0x40) row ^= last;  // Flip Y

    // Todo: I'm not 100% sure an access to OAM can't trigger the OAM bug while we're accessing this
    const u16 address = (tall ? tile & 0xFE : tile) * 0x10 + row * 2;
    return cgbMode && (flags & 0x8) ? address + 0x2000 : address;  // Use VRAM bank 2
}

/// Queues the last visible object, whose data was fetched.
void GameBoy::overlayObject() {
    const u8 flags = mode2XBus;
    const u8 palette = cgbMode ? flags & 0x7 : (flags >> 4) & 1;
    const u8 priority = priorityByIndex ? visibleObjects[visibleCount - 1] : 0;
    objectQueue.overlayRow(objectTileData[0], objectTileData[1], palette, flags & 0x80, priority, flags & 0x20);
    dataForSelectGlitch = vramPpuBlocked ? 0xFF : vram[objectLowLineAddress + 1];
    visibleCount--;
}

// Tiles.

u8 GameBoy::readVramForTiles(u16 address) {
    if (vramPpuBlocked) [[unlikely]] return 0xFF;
    if (hdmaInProgress) [[unlikely]] {
        addrForHdmaConflict = address;
        return 0;
    }
    // TODO: what if both?
    // TODO: what happens in the last and first M cycles?
    if (dmaCurrentDest <= 0xA0 && dmaCurrentDest > 0 && (dmaCurrentSrc & 0xE000) == 0x8000) [[unlikely]] {
        // DMAing from VRAM!
        // TODO: Research this when researching odd modes
        // TODO: probably not 100% on the first few reads during halt/stop modes
        const bool sleeping = halted || stopped;
        const unsigned offset = sleeping ? 0 : 1;
        const u16 source = (dmaCurrentSrc - offset) & 0x1FFF;
        if (!isCgb()) {
            address |= source;
        } else if (dmaPpuVramConflict) {
            address = (dmaPpuVramConflictAddr & 0x1FFF) | (address & 0x2000);
        } else if (dmaCyclesModulo && !sleeping) {
            address = (address & 0x2000) | source;
        } else {
            address &= 0x2000 | source;
            dmaPpuVramConflictAddr = address;
            dmaPpuVramConflict = !sleeping;
        }
        objectMemory[dmaCurrentDest - offset] = vramAt(address);
    }
    return vram[address];
}

void GameBoy::updateWxGlitch() {
    if (!isCgb()) return;
    const u8 wx = ioRegisters[io::WX];
    if (!(ioRegisters[io::LCDC] & lcdc::Window) || !wyTriggered) {
        wxGlitch = false;
    } else if (wx == 0) [[unlikely]] {
        // (positionInLine + 16 <= 8) is (positionInLine <= -8) in unsigned
        wxGlitch = u8(positionInLine + 16) <= 8 || (positionInLine == u8(-7) && fractionalScrolling);
    } else {
        wxGlitch = u8(positionInLine + 7 + windowBeingFetched) == wx;
    }
}

u16 GameBoy::tileIndexAddress() {
    const u8 control = ioRegisters[io::LCDC];
    if (!(control & lcdc::Window)) wxTriggered = false;
    const u16 map = control & (wxTriggered ? lcdc::WindowMap : lcdc::BackgroundMap) ? 0x1C00 : 0x1800;

    const u8 y = currentFetcherY();
    u8 x = 0;
    if (wxTriggered) {
        x = windowTileX;
    } else if (u8(positionInLine + 16) < 8) {
        x = ioRegisters[io::SCX] >> 3;
    } else {
        x = ((ioRegisters[io::SCX] + positionInLine + 8 - (isCgb() && !duringObjectFetch)) / 8) & 0x1F;
    }
    // This value is cached on the CGB-D and newer, so it cannot be used to mix tiles together
    fetcherY = y;
    return map + x + y / 8 * 32;
}

/// Of the lower byte of a row.
u16 GameBoy::tileDataAddress(u8 tile, u8 attributes, u8 y) const {
    u16 address = ioRegisters[io::LCDC] & lcdc::TileSelect ? tile * 0x10 : i8(tile) * 0x10 + 0x1000;
    if (attributes & 8) address += 0x2000;
    const u8 flipY = attributes & 0x40 ? 7 : 0;
    return address + ((y & 7) ^ flipY) * 2;
}

void GameBoy::fetchTileData(unsigned& cycles, bool upper) {
    u8& data = currentTileData[upper];
    if (wxGlitch) {
        data = currentTileData[!upper];
        return;
    }
    syncDma(cycles);

    /* Based on Matt Currie's research here:
       https://github.com/mattcurrie/mealybug-tearoom-tests/blob/master/the-comprehensive-game-boy-ppu-documentation.md#tileSel-bit-4
     */
    const bool glitched = tileSelectGlitch && !(lastTileset && (currentTile & 0x80));
    if (glitched) {
        data = lastTileset ? currentTile : dataForSelectGlitch;
    } else {
        data = readVramForTiles(lastTileDataAddress);
        if (upper) dataForSelectGlitch = data;
    }
    if (lastTileset && tileSelectGlitch) dataForSelectGlitch = readVramForTiles(lastTileDataAddress);
}

void GameBoy::pushFetchedTile() {
    fetcherState = fetch::Push;
    if (backgroundQueue.size() > 0) return;

    if (wyTriggered && !(ioRegisters[io::LCDC] & lcdc::Window) && !isCgb() && !noWindowPixelGlitch) [[unlikely]] {
        // See https://github.com/LIJI32/SameBoy/issues/278 for documentation
        const u8 position = positionInLine + 7;
        if (ioRegisters[io::WX] == (position > 167 ? 0 : position)) {
            backgroundQueue.restartWithEmptyPixel();
            return;
        }
    }

    backgroundQueue.pushRow(currentTileData[0], currentTileData[1], currentTileAttributes & 7,
                            currentTileAttributes & 0x80, currentTileAttributes & 0x20);
    fetcherState = fetch::TileT1;
}

void GameBoy::advanceFetcher(unsigned& cycles) {
    switch (fetcherState) {
        case fetch::TileT1:
            updateWxGlitch();
            lastTileIndexAddress = tileIndexAddress();
            break;

        case fetch::TileT2:
            if (wxGlitch) break;
            syncDma(cycles);
            currentTile = readVramForTiles(lastTileIndexAddress);
            /* The CGB actually accesses both the tile index AND the attributes in the same T-cycle.
               This probably means the CGB has a 16-bit data bus for the VRAM. */
            if (isCgb()) currentTileAttributes = readVramForTiles(lastTileIndexAddress + 0x2000);
            break;

        case fetch::LowerT1:
        case fetch::UpperT1:
            updateWxGlitch();
            lastTileset = ioRegisters[io::LCDC] & lcdc::TileSelect;
            lastTileDataAddress =
                tileDataAddress(currentTile, currentTileAttributes, isCgb() ? fetcherY : currentFetcherY());
            if (fetcherState == fetch::UpperT1) lastTileDataAddress++;
            break;

        case fetch::LowerT2: fetchTileData(cycles, false); break;

        case fetch::UpperT2: {
            const bool skipsPush = wxGlitch;
            fetchTileData(cycles, true);
            if (wxTriggered) windowTileX = (windowTileX + 1) & 0x1F;
            if (skipsPush) break;
            pushFetchedTile();
            return;
        }

        default: pushFetchedTile(); return;
    }
    fetcherState++;
}

// Pixels.

void GameBoy::renderPixel() {
    const u8 control = ioRegisters[io::LCDC];

    // Rendering (including scrolling adjustment) does not occur as long as an object at x=0 is pending
    if (visibleCount != 0 && ((control & lcdc::Objects) || isCgb()) && objectsX[visibleCount - 1] == 0) return;

    if (backgroundQueue.size() == 0) [[unlikely]] return;

    Pixel background;
    if (insertPixel) [[unlikely]] {
        insertPixel = false;
    } else {
        background = backgroundQueue.pop();
    }

    Pixel object;
    if (objectQueue.size()) object = objectQueue.pop();
    bool drawObject = object.color && (control & lcdc::Objects);
    bool backgroundFirst = background.background || (drawObject && object.background);

    // (positionInLine + 16 < 8) is (positionInLine < -8) in unsigned logic
    if (u8(positionInLine + 16) < 8) {
        const unsigned scroll = ioRegisters[io::SCX] & 7;
        if ((positionInLine & 7) == scroll) {
            positionInLine = u8(-8);
        } else if (windowBeingFetched && (positionInLine & 7) == 6 && scroll == 7) {
            positionInLine = u8(-8);  // TODO: Why does this happen?
        } else if (positionInLine == u8(-9)) {
            positionInLine = u8(-16);
            return;
        } else {
            fractionalScrolling = true;
        }
    }

    windowBeingFetched = false;

    // Drop pixels for scrollings
    if (positionInLine >= Width) {
        positionInLine++;
        return;
    }

    // Mixing
    bool backgroundOn = true;
    if (!(control & lcdc::Background)) {
        if (cgbMode) backgroundFirst = false;
        else backgroundOn = false;
    }

    u8 color = backgroundOn ? background.color : 0;
    if (color && backgroundFirst) drawObject = false;
    u32 shown = 0;
    if (drawObject) {
        color = object.color;
        // Todo: Verify access timings
        if (!cgbMode) color = (ioRegisters[object.palette ? io::OBP1 : io::OBP0] >> (color * 2)) & 3;
        shown = objectColors[object.palette * 4 + color];
    } else {
        if (!cgbMode) color = (ioRegisters[io::BGP] >> (color * 2)) & 3;
        shown = backgroundColors[background.palette * 4 + color];
    }
    screen[lcdX + currentLine * Width] = palettesPpuBlocked ? 0 : shown;

    positionInLine++;
    lcdX++;
}

}  // namespace gb
