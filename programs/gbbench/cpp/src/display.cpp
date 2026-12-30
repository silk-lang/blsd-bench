// The timing of the display.
//
// Each line is 456 cycles. Without scrolling, objects or a window:
// Mode 2 - 80  cycles / OAM Transfer
// Mode 3 - 172 cycles / Rendering
// Mode 0 - 204 cycles / HBlank
//
// Mode 1 is VBlank
#include "gameboy.hpp"

#include <algorithm>

namespace gb {

namespace {

constexpr int Mode2Length = 80;
constexpr u32 White = 0xFFFFFF;

}  // namespace

void GameBoy::vblank(Vblank kind) {
    cyclesSinceVblank = 0;

    if (isCgb() && kind == Vblank::Normal && frameRepeatCountdown > 0 && firstFrame) {
        host.frame(Vblank::Repeat);
        return;
    }
    const bool stoppedLcd = !isCgb() && stopped;
    if (!(ioRegisters[io::LCDC] & lcdc::Enable) || stoppedLcd || firstFrame) {
        std::fill(screen.begin(), screen.end(), White);
    }
    host.frame(kind);
}

void GameBoy::checkWindowLine() {
    if (!(ioRegisters[io::LCDC] & lcdc::Enable)) return;

    const u8 line = !isCgb() || doubleSpeed ? lyForComparison : currentLine;
    if ((ioRegisters[io::LCDC] & lcdc::Window) && ioRegisters[io::WY] == line) wyTriggered = true;
}

void GameBoy::updateStat() {
    if (!(ioRegisters[io::LCDC] & lcdc::Enable)) return;
    u8& stat = ioRegisters[io::STAT];
    if (dmaActive() && (stat & 3) == 2) stat &= ~3;

    const bool previous = statInterruptLine;
    // Set LY=LYC bit
    if (lyForComparison != NoLine || (!isCgb() && !doubleSpeed)) {
        if (lyForComparison == ioRegisters[io::LYC]) {
            lycInterruptLine = true;
            stat |= 4;
        } else {
            if (lyForComparison != NoLine) lycInterruptLine = false;
            stat &= ~4;
        }
    }

    switch (modeForInterrupt) {
        case 0: statInterruptLine = stat & 8; break;
        case 1: statInterruptLine = stat & 0x10; break;
        case 2: statInterruptLine = stat & 0x20; break;
        default: statInterruptLine = false;
    }

    // User requested a LY=LYC interrupt and the LY=LYC bit is on
    if ((stat & 0x40) && lycInterruptLine) statInterruptLine = true;

    if (statInterruptLine && !previous) ioRegisters[io::IF] |= 2;
}

void GameBoy::unblockMemory() {
    oamReadBlocked = false;
    vramReadBlocked = false;
    oamWriteBlocked = false;
    vramWriteBlocked = false;
}

void GameBoy::lcdOff() {
    // When the LCD is disabled, state is constant
    cyclesForLine = 0;
    displayState = LcdState::Start;
    displayCycles = 0;

    if (hdmaOnHblank && (ioRegisters[io::STAT] & 3)) hdmaOn = true;

    // When the LCD is off, LY is 0 and STAT mode is 0.
    ioRegisters[io::LY] = 0;
    setStatMode(0);
    unblockMemory();
    palettesBlocked = false;

    currentLine = 0;
    lyForComparison = 0;
    accessedOamRow = 0xFF;
    wyTriggered = false;
}

/// Lets the OAM DMA catch up in the middle of a batch.
void GameBoy::syncDma(unsigned& cycles) {
    if (!dmaActive()) [[likely]] return;
    unsigned offset = cycles - displayCycles;  // Time passed in 8MHz ticks
    if (!offset) return;
    cycles = displayCycles;
    if (!doubleSpeed) offset >>= 1;  // Convert to T-cycles
    const unsigned old = dmaCycles;
    dmaCycles = offset;
    runDma();
    dmaCycles = old - offset;
}

/// How long mode 3 takes at least, when nothing that has to be done pixel by pixel happens in it; otherwise 0.
u16 GameBoy::mode3BatchingLength() const {
    if (positionInLine != u8(-16)) return 0;
    if (hdmaOn || stopped || dmaActive() || wxTriggered) return 0;
    const u8 wx = ioRegisters[io::WX];
    const bool windowOn = ioRegisters[io::LCDC] & lcdc::Window;
    if (wyTriggered) {
        if (windowOn) {
            if (wx < 7 || wx == 166 || wx == 167) return 0;
        } else if (wx < 167 && !isCgb()) {
            return 0;
        }
    }

    // No objects or window, timing is trivial
    if (visibleCount == 0 && !(wyTriggered && windowOn)) return 167 + (ioRegisters[io::SCX] & 7);

    if (hdmaOnHblank) return 0;

    // A bit more than the maximum Mode 3 length
    constexpr u16 whole = 300;
    if (!(ioRegisters[io::STAT] & 0x8)) return whole;  // No HBlank interrupt
    if (!(interruptEnable & 2)) return whole;          // No STAT interrupt requested
    return 0;
}

u8 GameBoy::objectMatchX() const {
    const u8 x = positionInLine + 8;
    return x > u8(-16) ? 0 : x;
}

/// Whether the window starts at this pixel.
bool GameBoy::windowStarts() {
    const u8 wx = ioRegisters[io::WX];
    if (wx == 0) [[unlikely]] {
        return positionInLine == u8(-7) || (positionInLine == u8(-16) && (ioRegisters[io::SCX] & 7)) ||
               (positionInLine >= u8(-15) && positionInLine <= u8(-8));
    }
    if (wx >= 166 + isCgb()) return false;  // TODO: 166 on the CGB behaves a bit weird
    if (wx == u8(positionInLine + 7)) return true;
    if (!isCgb() && wx == u8(positionInLine + 6) && !wxJustChanged) {
        /* LCD-PPU horizontal desync! It only appears to happen on DMGs, but not all of them.
           This doesn't seem to be CPU revision dependent, but most revisions */
        if (lcdX > 0) lcdX--;
        return true;
    }
    return false;
}

/// After the last pixel of a line.
void GameBoy::finishRendering() {
    positionInLine = u8(-16);
    fractionalScrolling = false;

    // Make sure currentTileData[1] holds the last tile data byte read
    if (fetcherState == fetch::UpperT1 || fetcherState == fetch::UpperT2) currentTileData[1] = currentTileData[0];

    // Oh no! The PPU and LCD desynced! Fill the rest of the line with the last color.
    for (; lcdX != Width; lcdX++) {
        u32& pixel = screen[lcdX + currentLine * Width];
        pixel = lcdX == 0 ? backgroundColors[0] : (&pixel)[-1];
    }

    // TODO: Verify timing
    if (currentLine == Lines - 1) windowY = 0xFF;
    wxTriggered = !isCgb() && wyTriggered && (ioRegisters[io::LCDC] & lcdc::Window) && ioRegisters[io::WX] == 166;
    if (wxTriggered) {
        windowTileX = 1;
        windowY++;
    }

    if (!doubleSpeed) {
        setStatMode(0);
        modeForInterrupt = 0;
        unblockMemory();
        oamReadBlocked = isCgb();
    }
}

void GameBoy::enterVblank() {
    // Entering VBlank state triggers the OAM interrupt
    setStatMode(1);
    ioRegisters[io::IF] |= 1;
    if (!statInterruptLine && (ioRegisters[io::STAT] & 0x20)) ioRegisters[io::IF] |= 2;
    modeForInterrupt = 1;
    updateStat();

    vblank(Vblank::Normal);
    firstFrame = false;
}

/// Runs until the next moment when the window's line is compared, and returns the cycles that are left.
unsigned GameBoy::runToWindowCheck(unsigned cycles) {
    // TODO: When speed-switching while the LCD is on, the modulo might be affected. Odd-modes are going to be fun.
    const unsigned phase = doubleSpeed ? 6 : isCgb() ? 0 : 2;
    const unsigned cyclesToCheck = 8 - ((wyCheckModulo + phase) & 7);
    if (cycles < cyclesToCheck) return cycles;

    wyCheckScheduled = false;
    runDisplay(cyclesToCheck, true);
    checkWindowLine();
    if (displayState == LcdState::Pixel && isCgb() && !doubleSpeed) wyJustChecked = true;
    return cycles - cyclesToCheck;
}

void GameBoy::runDisplay(unsigned cycles, bool force) {
    if (wyTriggered) {
        wyCheckScheduled = false;
    } else if (wyCheckScheduled) {
        force = true;
        cycles = runToWindowCheck(cycles);
    }

    if ((ioRegisters[io::LCDC] & lcdc::Enable) &&
        int(cyclesForLine * 2 + cycles + displayCycles) > LineLength * 2) [[unlikely]] {
        const unsigned firstBatch = LineLength * 2 - cyclesForLine * 2 + displayCycles;
        runDisplay(firstBatch, force);
        cycles -= firstBatch;
        if (displayState == LcdState::HblankStart) {
            setStatMode(0);
            modeForInterrupt = 0;
            updateStat();
        }
        displayState = LcdState::Aborted;
        displayCycles = 0;
    }
    if (delayedHblankInterrupt && cycles && currentLine < Lines) [[unlikely]] {
        delayedHblankInterrupt = false;
        modeForInterrupt = 0;
        updateStat();
        modeForInterrupt = 3;
    }
    cyclesSinceVblank += cycles / 2;
    wyCheckModulo += cycles;
    frameRepeatCountdown -= std::min<u32>(cycles, frameRepeatCountdown);

    // The PPU does not advance while in STOP mode on the DMG
    if (stopped && !isCgb()) {
        if (cyclesSinceVblank >= FrameLength) vblank(Vblank::Artificial);
        return;
    }

    displayCycles += cycles;
    if (displayCycles <= 0) return;
    advanceDisplay(cycles, !force);
}

// What follows is one long routine that is left whenever the time is used up, and continued where it was: `state` is
// that place. A cycle here is two 8MHz ticks.
#define SLEEP(state, cycles)               \
    displayCycles -= (cycles) * 2;         \
    if (displayCycles <= 0) [[unlikely]] { \
        displayState = LcdState::state;    \
        return;                            \
    }                                      \
    [[fallthrough]];                       \
    case LcdState::state:

// Waits for that much time to be there, so that what comes can be done at once.
#define AWAIT_BATCH(state, cycles)                                \
    [[fallthrough]];                                              \
    case LcdState::state:                                         \
        if (allowBatching && displayCycles < (cycles) * 2) {      \
            displayState = LcdState::state;                       \
            return;                                               \
        }

/*
 TODO: It seems that the STAT register's mode bits are always "late" by 4 T-cycles.
       The PPU logic can be greatly simplified if that delay is simply emulated.
 */
void GameBoy::advanceDisplay(unsigned cycles, bool allowBatching) {
    int rest = 0;

    switch (displayState) {
        case LcdState::Start:
            wyCheckModulo = cycles;
            wyJustChecked = false;

            while (!(ioRegisters[io::LCDC] & lcdc::Enable)) {
                if (cyclesSinceVblank < FrameLength) {
                    SLEEP(Off, FrameLength - cyclesSinceVblank);
                }
                vblank(Vblank::LcdOff);
            }

            if (!isCgb()) {
                SLEEP(FirstLineDelay, 1);
            }

            // Handle mode 2 on the very first line 0
            currentLine = 0;
            windowY = 0xFF;
            wyTriggered = false;
            positionInLine = u8(-16);
            fractionalScrolling = false;

            lyForComparison = 0;
            setStatMode(0);
            modeForInterrupt = NoMode;
            unblockMemory();
            palettesBlocked = false;
            cyclesForLine = Mode2Length - 4;
            updateStat();
            SLEEP(FirstLineOam, Mode2Length - 4);

            oamWriteBlocked = true;
            cyclesForLine += 2;
            updateStat();
            SLEEP(FirstLineOamEnd, 2);

            visibleCount = 0;
            lineObjectCount = 0;
            cyclesForLine += 8;  // Mode 0 is shorter on the first line 0, so we add 8 extra cycles.

            setStatMode(3);
            modeForInterrupt = 3;

            oamWriteBlocked = true;
            oamReadBlocked = true;
            vramReadBlocked = vramWriteBlocked = doubleSpeed || !isCgb();
            cyclesForLine += 2;
            SLEEP(FirstLineMode3, 2);

            palettesBlocked = true;
            cyclesForLine += 3;
            SLEEP(FirstLinePalettes, 3);

            vramReadBlocked = true;
            vramWriteBlocked = true;
            wxTriggered = false;
            goto mode3;

        // Mode 3 was still going on when the line ended.
        case LcdState::Aborted:
        aborted:
            // TODO: Timing of things in this scenario is almost completely untested
            if (currentLine < Lines) {
                for (; lcdX < Width; lcdX++) screen[lcdX + currentLine * Width] = White;
            }
            visibleCount = lineObjectCount;
            currentLine++;
            checkWindowLine();
            cyclesForLine = 0;
            if (currentLine != Lines) {
                cyclesForLine = 2;
                SLEEP(AbortedLineStart, 2);
                ioRegisters[io::LY] = currentLine;
                if (abortedInsidePicture()) delayedHblankInterrupt = true;
                updateStat();
                positionInLine = u8(-15);
                goto mode3;
            }
            if (abortedInsidePicture()) delayedHblankInterrupt = true;
            positionInLine = u8(-16);
            fractionalScrolling = false;

            while (true) {
                // Lines 0 - 143
                for (; currentLine < Lines; currentLine++) {
                    checkWindowLine();

                    oamWriteBlocked = isCgb() && !doubleSpeed;
                    accessedOamRow = 0;

                    SLEEP(LineStart, 2);
                    oamWriteBlocked = isCgb();

                    SLEEP(LineOamWrites, 1);
                    ioRegisters[io::LY] = currentLine;
                    oamReadBlocked = !doubleSpeed || isCgb();
                    lyForComparison = currentLine ? NoLine : 0;

                    /* The OAM STAT interrupt occurs 1 T-cycle before STAT actually changes, except on line 0.
                     PPU glitch? */
                    if (currentLine != 0) {
                        modeForInterrupt = 2;
                        setStatMode(0);
                    } else if (!isCgb()) {
                        setStatMode(0);
                    }
                    updateStat();

                    SLEEP(LineBeforeOam, 1);
                    oamReadBlocked = true;
                    setStatMode(2);
                    modeForInterrupt = 2;
                    oamWriteBlocked = true;
                    lyForComparison = currentLine;
                    checkWindowLine();

                    updateStat();
                    modeForInterrupt = NoMode;
                    updateStat();
                    visibleCount = 0;
                    lineObjectCount = 0;

                    if (!dmaActive() && !oamPpuBlocked) {
                        AWAIT_BATCH(OamSearchBatch, Mode2Length);
                    }
                    for (oamSearchIndex = 0; oamSearchIndex < 40; oamSearchIndex++) {
                        // The CGB does not care about the accessed OAM row as there's no OAM bug
                        if (isCgb()) addObject(oamSearchIndex);
                        SLEEP(OamSearch, 2);
                        if (!isCgb()) {
                            addObject(oamSearchIndex);
                            accessedOamRow = (oamSearchIndex & ~1) * 4 + 8;
                        }
                        if (oamSearchIndex == 37) {
                            vramReadBlocked = !isCgb();
                            vramWriteBlocked = false;
                            palettesBlocked = false;
                            oamWriteBlocked = isCgb();
                        }
                    }
                    cyclesForLine = Mode2Length + 4;
                    lineObjectCount = visibleCount;
                    accessedOamRow = 0xFF;
                    setStatMode(3);
                    modeForInterrupt = 3;
                    vramReadBlocked = true;
                    vramWriteBlocked = true;
                    palettesBlocked = false;
                    oamWriteBlocked = true;
                    oamReadBlocked = true;

                    updateStat();

                    cyclesForLine += 3;
                    SLEEP(Mode3Start, 3);

                    palettesBlocked = true;
                    cyclesForLine += 2;
                    SLEEP(Mode3Palettes, 2);

                mode3:
                    noWindowPixelGlitch = false;

                    // Fill the queue with 8 pixels of "junk", it's going to be dropped anyway.
                    objectQueue.clear();
                    backgroundQueue.pushRow(0, 0, 0, false, false);
                    lcdX = 0;

                    // The actual rendering cycle
                    fetcherState = fetch::TileT1;
                    mode3Batch = mode3BatchingLength();
                    if (mode3Batch) {
                        AWAIT_BATCH(Mode3Batch, mode3Batch);
                        if (displayCycles / 2 >= mode3Batch) {
                            // Successfully batched!
                            lcdX = positionInLine = Width;
                            cyclesForLine += mode3Batch;
                            renderLine();
                            SLEEP(Mode3Batched, mode3Batch);
                            goto rendered;
                        }
                    }

                    while (true) {
                        /* TODO: It appears that WX checks if the window begins *next* pixel, not *this* pixel. For
                           this reason, WX=167 has no effect at all (It checks if the PPU X position is 161, which
                           never happens) and WX=166 has weird artifacts (It appears to activate the window during
                           HBlank, as PPU X is temporarily 160 at that point. The code should be updated to represent
                           this, and this will fix the time travel hack in WX's access conflict code. */
                        wx166Glitch = false;
                        if (wyJustChecked) [[unlikely]] {
                            wyJustChecked = false;
                        } else if (!wxTriggered && wyTriggered && (ioRegisters[io::LCDC] & lcdc::Window)) {
                            if (windowStarts()) {
                                windowY++;
                                windowTileX = 0;
                                backgroundQueue.clear();
                                // TODO: Verify fetcher access timings in this case
                                if (ioRegisters[io::WX] == 0 && (ioRegisters[io::SCX] & 7) && !isCgb()) {
                                    cyclesForLine += 1;
                                    SLEEP(WindowDelay, 1);
                                } else if (ioRegisters[io::WX] == 166) {
                                    wx166Glitch = true;
                                }
                                wxTriggered = true;
                                fetcherState = fetch::TileT1;
                                windowBeingFetched = true;
                            } else if (!isCgb() && ioRegisters[io::WX] == 166 && positionInLine + 7 == 166) {
                                windowY++;
                            }
                        }

                        if (ioRegisters[io::WX] == u8(positionInLine + 7) && (!isCgb() || ioRegisters[io::WX] == 0) &&
                            wxTriggered && !windowBeingFetched && fetcherState == fetch::TileT1 &&
                            backgroundQueue.size() == 8) [[unlikely]] {
                            // Insert a pixel right at the queue's end
                            insertPixel = true;
                        }

                        /* When the object enabled bit is off, this proccess is skipped entirely on the DMG, but not on
                           the CGB. On the CGB, this bit is checked only when the pixel is actually popped from the
                           queue. */
                        while (visibleCount != 0 && objectsX[visibleCount - 1] < objectMatchX()) visibleCount--;

                        duringObjectFetch = true;
                        while (visibleCount != 0 && ((ioRegisters[io::LCDC] & lcdc::Objects) || isCgb()) &&
                               objectsX[visibleCount - 1] == objectMatchX()) {
                            while (fetcherState < fetch::UpperT2 || backgroundQueue.size() == 0) {
                                advanceFetcher(cycles);
                                cyclesForLine++;
                                SLEEP(ObjectAwaitsTile, 1);
                                if (objectFetchAborted) goto objectsDone;
                            }

                            // TODO: Can this be deleted?
                            advanceFetcher(cycles);
                            cyclesForLine++;
                            SLEEP(ObjectAwaitsFetcher, 1);
                            if (objectFetchAborted) goto objectsDone;

                            advanceFetcher(cycles);
                            syncDma(cycles);
                            mode2YBus = readOamForObjects(visibleObjects[visibleCount - 1] * 4 + 2);
                            mode2XBus = readOamForObjects(visibleObjects[visibleCount - 1] * 4 + 3);

                            cyclesForLine += 2;
                            SLEEP(ObjectFlags, 2);
                            if (objectFetchAborted) goto objectsDone;

                            // TODO: timing not verified
                            syncDma(cycles);
                            objectLowLineAddress =
                                objectLineAddress(objectsY[visibleCount - 1], mode2YBus, mode2XBus);
                            objectTileData[0] = readVramForTiles(objectLowLineAddress);

                            cyclesForLine += 2;
                            SLEEP(ObjectLower, 2);
                            if (objectFetchAborted) goto objectsDone;

                            duringObjectFetch = false;
                            cyclesForLine++;
                            objectLowLineAddress =
                                objectLineAddress(objectsY[visibleCount - 1], mode2YBus, mode2XBus);
                            syncDma(cycles);
                            objectTileData[1] = readVramForTiles(objectLowLineAddress + 1);
                            SLEEP(ObjectUpper, 1);

                            overlayObject();
                        }

                    objectsDone:
                        objectFetchAborted = false;
                        duringObjectFetch = false;

                        renderPixel();
                        advanceFetcher(cycles);
                        if (positionInLine == Width) break;

                        cyclesForLine++;
                        SLEEP(Pixel, 1);
                        if (wx166Glitch) [[unlikely]] {
                            modeForInterrupt = 0;
                            updateStat();
                        }
                    }

                rendered:
                    finishRendering();

                    cyclesForLine++;
                    SLEEP(HblankStart, 1);

                    setStatMode(0);
                    modeForInterrupt = 0;
                    unblockMemory();
                    updateStat();

                    // Todo: Measure this value
                    cyclesForLine += 2;
                    SLEEP(HblankInterrupt, 2);
                    palettesBlocked = !doubleSpeed;

                    if (hdmaOnHblank && !halted && !stopped) hdmaOn = true;

                    cyclesForLine += 2;
                    SLEEP(HblankDma, 2);
                    palettesBlocked = false;

                    if (cyclesForLine > LineLength - 2) {
                        cyclesForLine = 0;
                        SLEEP(LineTooLong, LineLength);
                        goto aborted;
                    }

                    rest = LineLength - cyclesForLine - 2;
                    cyclesForLine = 0;
                    SLEEP(HblankRest, rest);

                    cyclesForLine = 0;
                    SLEEP(HblankEnd, 2);
                    if (currentLine != Lines - 1) modeForInterrupt = 2;
                }

                // Lines 144 - 152
                for (; currentLine < VirtualLines - 1; currentLine++) {
                    lyForComparison = NoLine;
                    updateStat();
                    SLEEP(VblankLineStart, 2);
                    ioRegisters[io::LY] = currentLine;
                    if (currentLine == Lines && !statInterruptLine && (ioRegisters[io::STAT] & 0x20)) {
                        ioRegisters[io::IF] |= 2;
                    }
                    SLEEP(VblankLineLy, 2);
                    if (delayedHblankInterrupt) {
                        delayedHblankInterrupt = false;
                        modeForInterrupt = 0;
                    }
                    lyForComparison = currentLine;
                    updateStat();
                    SLEEP(VblankLineInterrupt, 1);

                    if (currentLine == Lines) enterVblank();

                    /* 3640 is just a few cycles less than 4 lines, no clue where the
                       AGB constant comes from (These are measured and confirmed)  */
                    frameRepeatCountdown = Lines * LineLength * 2 + 3640;  // 8MHz units
                    frameRepeatCountdown -= std::min<u32>(displayCycles, frameRepeatCountdown);

                    SLEEP(VblankLineRest, LineLength - 5);
                }

                // Line 153
                lyForComparison = NoLine;
                updateStat();
                SLEEP(LastLineStart, 2);
                ioRegisters[io::LY] = 153;
                SLEEP(LastLineLy, isCgb() ? 2 : 4);

                if (!isCgb() && !doubleSpeed) ioRegisters[io::LY] = 0;
                lyForComparison = 153;
                updateStat();
                SLEEP(LastLineLyZero, isCgb() ? 4 : 2);

                ioRegisters[io::LY] = 0;
                lyForComparison = isCgb() || doubleSpeed ? 153 : NoLine;
                updateStat();
                SLEEP(LastLineCompareOff, 4);

                lyForComparison = 0;
                updateStat();
                SLEEP(LastLineCompareZero, 12);  // Writing to LYC during this period on a CGB has side effects
                SLEEP(LastLineRest, LineLength - 24);

                currentLine = 0;
                wyTriggered = false;
            }
    }
}

#undef SLEEP
#undef AWAIT_BATCH

}  // namespace gb
