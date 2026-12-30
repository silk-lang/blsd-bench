// Where the display is in a frame. It sleeps after each of these.
#pragma once

#include "types.hpp"

namespace gb {

enum class LcdState : u8 {
    Start,
    Off,

    // The first line after the LCD was turned on
    FirstLineDelay,
    FirstLineOam,
    FirstLineOamEnd,
    FirstLineMode3,
    FirstLinePalettes,

    // Mode 2
    LineStart,
    LineOamWrites,
    LineBeforeOam,
    OamSearchBatch,
    OamSearch,

    // Mode 3
    Mode3Start,
    Mode3Palettes,
    Mode3Batch,
    Mode3Batched,
    WindowDelay,
    ObjectAwaitsTile,
    ObjectAwaitsFetcher,
    ObjectFlags,
    ObjectLower,
    ObjectUpper,
    Pixel,

    // Mode 0
    HblankStart,
    HblankInterrupt,
    HblankDma,
    HblankRest,
    HblankEnd,
    LineTooLong,
    Aborted,
    AbortedLineStart,

    // Mode 1
    VblankLineStart,
    VblankLineLy,
    VblankLineInterrupt,
    VblankLineRest,
    LastLineStart,
    LastLineLy,
    LastLineLyZero,
    LastLineCompareOff,
    LastLineCompareZero,
    LastLineRest,
};

}  // namespace gb
