// Copying to the OAM, and the CGB's to VRAM.
#include "gameboy.hpp"

namespace gb {

void GameBoy::startDma(u8 value) {
    dmaRestarting = dmaCurrentDest != 0xA1 && dmaCurrentDest != 0xA0;
    dmaCycles = 0;
    dmaCyclesModulo = 2;
    dmaCurrentDest = 0xFF;
    dmaCurrentSrc = value << 8;
    ioRegisters[io::DMA] = value;
    updateStat();
}

void GameBoy::runDma() {
    if (!dmaActive()) return;
    if (halted || stopped) [[unlikely]] return;

    int cycles = dmaCycles + dmaCyclesModulo;
    inDmaRead = true;
    while (cycles >= 4) {
        cycles -= 4;
        if (dmaCurrentDest >= 0xA0) {
            dmaCurrentDest++;
            if (displayState == LcdState::OamSearch) {
                ioRegisters[io::STAT] |= 2;
                updateStat();
            }
            break;
        }
        const bool blocked = hdmaInProgress && (hdmaStepsLeft > 1 || (hdmaCurrentDest & 0xF) != 0xF);
        if (!blocked) [[likely]] {
            u8& target = objectMemory[dmaCurrentDest];
            if (dmaCurrentSrc < 0xE000) target = readMemory(dmaCurrentSrc);
            else target = isCgb() ? 0xFF : readMemory(dmaCurrentSrc & ~0x2000);
        }
        dmaCurrentDest++;

        // dmaCurrentSrc must be the correct value during readMemory
        dmaCurrentSrc++;
        dmaPpuVramConflict = false;
    }
    inDmaRead = false;
    dmaCyclesModulo = cycles;
    dmaCycles = 0;
}

void GameBoy::writeHdma(u8 ioRegister, u8 value) {
    if (!cgbMode) return;
    switch (ioRegister) {
        case io::HDMA1:
            hdmaCurrentSrc = (hdmaCurrentSrc & 0xF0) | (value << 8);
            // Range 0xE*** like 0xF***  and can't overflow (with 0x800 bytes) to anything meaningful
            if (hdmaCurrentSrc >= 0xE000) hdmaCurrentSrc |= 0xF000;
            break;
        case io::HDMA2: hdmaCurrentSrc = (hdmaCurrentSrc & 0xFF00) | (value & 0xF0); break;
        case io::HDMA3: hdmaCurrentDest = (hdmaCurrentDest & 0xF0) | (value << 8); break;
        case io::HDMA4: hdmaCurrentDest = (hdmaCurrentDest & 0xFF00) | (value & 0xF0); break;
        case io::HDMA5:
            hdmaStepsLeft = (value & 0x7F) + 1;
            if (!(value & 0x80) && hdmaOnHblank) {
                hdmaOnHblank = false;
                break;
            }
            hdmaOnHblank = value & 0x80;
            hdmaOn = !hdmaOnHblank ||
                     ((ioRegisters[io::STAT] & 3) == 0 && displayState != LcdState::LineBeforeOam);
            break;
    }
}

void GameBoy::runHdma() {
    constexpr u16 NoConflict = 0xFFFF;
    const u8 cycles = doubleSpeed ? 4 : 2;
    const unsigned bank = vramBank ? 0x2000 : 0;
    const auto store = [&](unsigned address, u8 byte) {
        vram[bank + address] = byte;
        // TODO: vramWriteBlocked might not be the correct timing
        if (vramWriteBlocked) vram[(bank ^ 0x2000) + address] = byte;
    };

    // TODO: This portion of code is probably inaccurate because it probably depends on my specific GB-Live32
    addrForHdmaConflict = NoConflict;
    hdmaInProgress = true;
    advanceCycles(cycles);
    while (hdmaOn) {
        u8 byte = dataBus;
        addrForHdmaConflict = NoConflict;

        if (hdmaCurrentSrc < 0x8000 || (hdmaCurrentSrc & 0xE000) == 0xC000 || (hdmaCurrentSrc & 0xE000) == 0xA000) {
            byte = readMemory(hdmaCurrentSrc);
        }
        if (dmaActive() && (dmaCyclesModulo == 2 || doubleSpeed)) writeOam(hdmaCurrentSrc & 0xFF, byte);
        hdmaCurrentSrc++;
        advanceCycles(cycles);
        if (addrForHdmaConflict == NoConflict) {
            store(hdmaCurrentDest & 0x1FFF, byte);
        } else {
            // These corruptions revision (unit?) specific in single speed. They happen only on my CGB-E.
            // TODO: there are *some* scenarions in single speed mode where this write doesn't happen. What's the logic?
            addrForHdmaConflict &= 0x1FFF;
            store(hdmaCurrentDest & addrForHdmaConflict, byte);
        }
        hdmaCurrentDest++;

        if ((hdmaCurrentDest & 0xF) == 0) {
            if (--hdmaStepsLeft == 0 || hdmaCurrentDest == 0) {
                hdmaOn = false;
                hdmaOnHblank = false;
            } else if (hdmaOnHblank) {
                hdmaOn = false;
            }
        }
    }
    hdmaInProgress = false;  // TODO: timing? (affects VRAM reads)
    if (!doubleSpeed) advanceCycles(2);
}

}  // namespace gb
