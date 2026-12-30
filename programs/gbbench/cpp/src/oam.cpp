// The object memory, and what the DMG does to it when the CPU touches it at the wrong time.
#include "gameboy.hpp"

namespace gb {

namespace {

constexpr u16 glitchWrite(u16 a, u16 b, u16 c) { return ((a ^ c) & (b ^ c)) ^ c; }
constexpr u16 glitchRead(u16 a, u16 b, u16 c) { return b | (a & c); }
constexpr u16 glitchSecondary(u16 a, u16 b, u16 c, u16 d) { return (b & (a | c | d)) | (a & c & d); }
constexpr u16 majority(u16 a, u16 b, u16 c) { return (a & b) | (a & c) | (b & c); }

/// Everything in this specific case is *extremely* revision and instance specific.
constexpr u16 glitchTertiary(unsigned row, u16 a, u16 b, u16 c, u16 d, u16 e) {
    if (row == 0x20) return (c & (a | b | d | e)) | (a & b & d & e);
    if (row == 0x60) return (c & (a | b | d | e)) | (b & d & e);
    return c | (a & b & d & e);
}

/* On my DMG, some cases are non-deterministic, while on some other DMGs they yield constant zeros.
   The non deterministic cases are affected by (on the row 40 case) 34, 36, 3e and 28, and potentially
   others. For my own sanity I'm going to emulate the DMGs that output zeros. */
constexpr u16 glitchQuaternary(u16 b, u16 c, u16 d, u16 e, u16 f, u16 g, u16 h) {
    return (e & (h | g | (~d & f) | c | b)) | (c & g & h);
}

constexpr bool inOam(u16 address) { return address >= 0xFE00 && address < 0xFF00; }

}  // namespace

void GameBoy::setOamWord(unsigned at, u16 value) {
    objectMemory[at] = value & 0xFF;
    objectMemory[at + 1] = value >> 8;
}

void GameBoy::copyOamRow(unsigned to, unsigned from) {
    for (unsigned i = 0; i < 8; i++) objectMemory[to + i] = objectMemory[from + i];
}

u8 GameBoy::readOam(u8 address) const {
    if (address < OamSize) return objectMemory[address];
    return isCgb() ? (address & 0xF0) | (address >> 4) : 0;
}

void GameBoy::writeOam(u8 address, u8 value) {
    if (address < OamSize) objectMemory[address] = value;
}

void GameBoy::triggerOamBug(u16 address) {
    if (isCgb() || !inOam(address)) return;

    syncDisplay();
    const unsigned row = accessedOamRow;
    if (row == 0xFF || row < 8) return;
    setOamWord(row, glitchWrite(oamWord(row), oamWord(row - 8), oamWord(row - 4)));
    for (unsigned i = 2; i < 8; i++) objectMemory[row + i] = objectMemory[row - 8 + i];
}

void GameBoy::corruptSecondaryRead() {
    const unsigned row = accessedOamRow;
    if (row >= 0x98) return;
    setOamWord(row - 8, glitchSecondary(oamWord(row - 0x10), oamWord(row - 8), oamWord(row), oamWord(row - 4)));
    copyOamRow(row - 0x10, row - 8);
}

void GameBoy::corruptTertiaryRead() {
    const unsigned row = accessedOamRow;
    if (row >= 0x98) return;
    /* On some instances, the corruption row is copied to the first row for some accessed row. On my DMG it happens
     for row 80, and on my MGB it happens on row 60. Some instances only copy odd or even bytes. Additionally,
     for some instances on accessed rows that do not affect the first row, the last two bytes of the preceeding
     row are also corrupted in a non-deterministic probability. */
    setOamWord(row - 8, glitchTertiary(row, oamWord(row), oamWord(row - 4), oamWord(row - 8), oamWord(row - 0x10),
                                       oamWord(row - 0x20)));
    for (unsigned i = 0; i < 8; i++) {
        objectMemory[row - 0x10 + i] = objectMemory[row - 0x20 + i] = objectMemory[row - 8 + i];
    }
}

void GameBoy::corruptQuaternaryRead() {
    const unsigned row = accessedOamRow;
    setOamWord(row - 8, glitchQuaternary(oamWord(row), oamWord(row - 4), oamWord(row - 6), oamWord(row - 8),
                                         oamWord(row - 14), oamWord(row - 0x10), oamWord(row - 0x20)));
    for (unsigned i = 0; i < 8; i++) {
        objectMemory[row - 0x10 + i] = objectMemory[row - 0x20 + i] = objectMemory[row - 8 + i];
    }
}

void GameBoy::triggerOamBugRead(u16 address) {
    if (isCgb() || !inOam(address)) return;

    const unsigned row = accessedOamRow;
    if (row == 0xFF || row < 8) return;
    if ((row & 0x18) == 0x10) {
        corruptSecondaryRead();
    } else if ((row & 0x18) == 0x00) {
        if (row == 0x40) corruptQuaternaryRead();
        else corruptTertiaryRead();
    } else {
        const u16 value = glitchRead(oamWord(row), oamWord(row - 8), oamWord(row - 4));
        setOamWord(row, value);
        setOamWord(row - 8, value);
    }
    copyOamRow(row, row - 8);
    if (row == 0x80) copyOamRow(0, row);
}

/// A read while the display uses the OAM, but doesn't write it.
void GameBoy::corruptBlockedRead(u16 address) {
    if (address >= 0xFEA0) return;
    const unsigned row = address & 0xF8;
    if (accessedOamRow == 0) {
        const u16 value = glitchRead(oamWord(0), oamWord(row), oamWord(address & 0xFE));
        setOamWord(row, value);
        setOamWord(0, value);
        for (unsigned i = 2; i < 8; i++) objectMemory[i] = objectMemory[row + i];
    } else if (accessedOamRow == 0xA0) {
        const unsigned target = (address & 6) | 0x98;
        const u16 a = oamWord(0x9C);
        const u16 b = oamWord(target);
        switch (address & 6) {
            // Probably instance specific
            case 0: setOamWord(target, majority(a, b, oamWord(row))); break;
            case 2: setOamWord(target, majority(a, b, oamWord(address & 0xFE))); break;
            case 4: break;  // No additional corruption
            case 6: setOamWord(target, glitchRead(a, b, oamWord(row))); break;
        }
        copyOamRow(row, 0x98);
    }
}

u8 GameBoy::readOamArea(u16 address) {
    syncDisplay();
    if (oamWriteBlocked && !isCgb()) {
        triggerOamBugRead(address);
        return 0xFF;
    }

    // Todo: Does reading from OAM during DMA causes the OAM bug?
    if (dmaActive() && (dmaCurrentDest != 0 || dmaRestarting)) return 0xFF;

    if (oamReadBlocked) {
        if (!isCgb()) corruptBlockedRead(address);
        return 0xFF;
    }

    return readOam(address & 0xFF);
}

void GameBoy::writeOamArea(u16 address, u8 value) {
    syncDisplay();
    if (oamWriteBlocked) {
        triggerOamBug(address);
        return;
    }

    // Todo: Does writing to OAM during DMA causes the OAM bug?
    if (dmaActive()) return;

    if (isCgb()) {
        writeOam(address & 0xFF, value);
        return;
    }

    if (address >= 0xFEA0) {
        if (accessedOamRow == 0) objectMemory[address & 0x7] = value;
        return;
    }

    const unsigned row = address & 0xF8;
    if (accessedOamRow == 0xA0) {
        for (unsigned i = 0; i < 8; i++) {
            u8& byte = objectMemory[row + i];
            const u8 last = objectMemory[0x98 + i];
            byte = (i & 6) != (address & 6) ? last : u8(glitchWrite(byte, objectMemory[0x9C], last));
        }
    }

    objectMemory[address & 0xFF] = value;

    if (accessedOamRow == 0) {
        objectMemory[0] = glitchWrite(objectMemory[0], objectMemory[row], objectMemory[address & 0xFE]);
        objectMemory[1] = glitchWrite(objectMemory[1], objectMemory[row + 1], objectMemory[(address & 0xFE) | 1]);
        for (unsigned i = 2; i < 8; i++) objectMemory[i] = objectMemory[row + i];
    }
}

}  // namespace gb
