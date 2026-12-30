// The memory map, and the registers in it.
#include "gameboy.hpp"

namespace gb {

namespace {

/// How long the cartridge's data bus keeps its last value, in 8MHz ticks.
constexpr u32 DataBusDecay = 12;

constexpr bool isAudioRegister(u8 ioRegister) { return ioRegister >= io::NR10 && ioRegister <= io::WAV_END; }

}  // namespace

GameBoy::Bus GameBoy::busOf(u16 address) const {
    if (address >= 0x8000 && address < 0xA000) return Bus::Vram;
    return address >= 0xC000 && isCgb() ? Bus::Ram : Bus::Main;
}

/// Whether the OAM DMA is using the bus of that address.
bool GameBoy::usedByDma(u16 address) const {
    if (!dmaActive() || address >= 0xFE00 || hdmaInProgress) return false;
    if (dmaCurrentDest == 0xFF || dmaCurrentDest == 0x0) return false;  // Warm up
    if (dmaCurrentSrc == address) return false;                        // Shortcut for DMA access flow
    if (dmaCurrentSrc >= 0xE000 && (dmaCurrentSrc & ~0x2000) == address) return false;
    if (isCgb()) {
        if (address >= 0xC000) return busOf(dmaCurrentSrc) != Bus::Vram;
        if (dmaCurrentSrc >= 0xE000) return busOf(address) != Bus::Vram;
    }
    return busOf(address) == busOf(dmaCurrentSrc);
}

u8 GameBoy::readMemory(u16 address) {
    if (usedByDma(address)) [[unlikely]] {
        // This is cart specific! Everdrive 7X on a CGB-A or 0 behaves differently.
        if (isCgb() && busOf(address) == Bus::Main && dmaCurrentSrc >= 0xE000) return 0xFF;

        if (isCgb() && busOf(dmaCurrentSrc) != Bus::Ram && address >= 0xC000) {
            // TODO: this should probably affect the DMA dest as well
            address = ((dmaCurrentSrc - 1) & 0x1000) | (address & 0xFFF) | 0xC000;
        } else if (isCgb() && dmaCurrentSrc >= 0xE000 && address >= 0xC000) {
            // TODO: this should probably affect the DMA dest as well
            address = ((dmaCurrentSrc - 1) & 0x1000) | (address & 0xFFF) | 0xC000;
        } else {
            address = dmaCurrentSrc - 1;
        }
    }
    const u8 data = readMapped(address);

    /* TODO: this is very naïve due to my lack of a cart that properly handles open-bus scnenarios,
             but should be good enough */
    if (busOf(address) == Bus::Main && address < 0xFF00) {
        if (openBus) [[unlikely]] {
            openBus = false;
        } else {
            dataBus = data;
            dataBusDecay = DataBusDecay;
        }
    }
    return data;
}

u8 GameBoy::readMapped(u16 address) {
    switch (address >> 12) {
        case 0x0: case 0x1: case 0x2: case 0x3: return readRom(address);
        case 0x4: case 0x5: case 0x6: case 0x7: return readBankedRom(address);
        case 0x8: case 0x9: return readVram(address);
        case 0xA: case 0xB: return readCartridgeRam(address);
        case 0xC: case 0xE: return ram[address & 0x0FFF];
        case 0xD: return ram[(address & 0x0FFF) + ramBank * 0x1000];
        default: return readHighMemory(address);
    }
}

u8 GameBoy::readRom(u16 address) const {
    if (!bootRomFinished) {
        if (address < 0x100 || (address >= 0x200 && address < 0x900 && isCgb())) return bootRom[address];
    }
    return rom[((address & 0x3FFF) + banks.rom0 * 0x4000) & (rom.size() - 1)];
}

u8 GameBoy::readBankedRom(u16 address) const {
    return rom[((address & 0x3FFF) + banks.rom * 0x4000) & (rom.size() - 1)];
}

u8 GameBoy::readVram(u16 address) {
    // Prevent syncing from a DMA read. Batching doesn't happen during DMA anyway.
    if (!dmaActive()) [[likely]] syncDisplay();

    if (vramReadBlocked && !inDmaRead) [[unlikely]] return 0xFF;

    if (displayState == LcdState::HblankStart) [[unlikely]] {
        if (!isCgb()) {
            if ((address & 0x1000) && !(lastTileDataAddress & 0x1000)) address &= ~0x1000;  // TODO: verify
        } else if (!doubleSpeed) {
            if (address & 0x1000) {
                address = lastTileIndexAddress;
            } else if (lastTileDataAddress & 0x1000) {
                const u8 previous = cpuVramBus;
                cpuVramBus = vramAt(address);
                return previous;
            } else {
                address = lastTileDataAddress;
            }
        }
    }
    return cpuVramBus = vramAt(address);
}

u8 GameBoy::readCartridgeRam(u16 address) {
    if (!banks.ramEnabled || cartridgeRam.empty()) {
        openBus = true;
        return dataBus;
    }
    const u8 value = cartridgeRam[cartridgeRamIndex(address)];
    return cartridge.mapper == Mapper::Mbc2 ? value | 0xF0 : value;
}

u8 GameBoy::readHighMemory(u16 address) {
    if (address < 0xFE00) return ram[(address & 0x0FFF) + ramBank * 0x1000];
    if (address < 0xFF00) return readOamArea(address);
    if (address < 0xFF80) return readIo(address & 0x7F);
    if (address == 0xFFFF) return interruptEnable;
    return hram[address - 0xFF80];
}

void GameBoy::writeMemory(u16 address, u8 value) {
    if (busOf(address) == Bus::Main && address < 0xFF00) {
        dataBus = value;
        dataBusDecay = DataBusDecay;
    }

    if (usedByDma(address)) [[unlikely]] {
        // This is cart specific! Everdrive 7X on a CGB-A or 0 behaves differently.
        if (isCgb() && busOf(address) == Bus::Main && dmaCurrentSrc >= 0xE000) return;

        if (isCgb() && (dmaCurrentSrc < 0xC000 || dmaCurrentSrc >= 0xE000) && address >= 0xC000) {
            // TODO: this should probably affect the DMA dest as well
            address = ((dmaCurrentSrc - 1) & 0x1000) | (address & 0xFFF) | 0xC000;
        } else {
            address = dmaCurrentSrc - 1;
            if (isCgb()) {
                if (address >= 0xA000) return;
                objectMemory[dmaCurrentDest - 1] = 0;
            } else if (address >= 0xA000) {
                objectMemory[dmaCurrentDest - 1] &= value;
                return;
            }
        }
    }
    writeMapped(address, value);
}

void GameBoy::writeMapped(u16 address, u8 value) {
    switch (address >> 12) {
        case 0x8: case 0x9: writeVram(address, value); break;
        case 0xA: case 0xB: writeCartridgeRam(address, value); break;
        case 0xC: case 0xE: ram[address & 0x0FFF] = value; break;
        case 0xD: ram[(address & 0x0FFF) + ramBank * 0x1000] = value; break;
        case 0xF: writeHighMemory(address, value); break;
        default: writeMapper(address, value); break;
    }
}

void GameBoy::writeVram(u16 address, u8 value) {
    syncDisplay();
    if (vramWriteBlocked) [[unlikely]] return;
    vram[(address & 0x1FFF) + (vramBank ? 0x2000 : 0)] = value;
}

void GameBoy::writeCartridgeRam(u16 address, u8 value) {
    if (!banks.ramEnabled || cartridgeRam.empty()) return;
    cartridgeRam[cartridgeRamIndex(address)] = value;
}

void GameBoy::writeHighMemory(u16 address, u8 value) {
    if (address < 0xFE00) {
        ram[(address & 0x0FFF) + ramBank * 0x1000] = value;
    } else if (address < 0xFF00) {
        writeOamArea(address, value);
    } else if (address < 0xFF80) {
        writeIo(address & 0x7F, value);
    } else if (address == 0xFFFF) {
        syncDisplay();
        interruptEnable = value;
    } else {
        hram[address - 0xFF80] = value;
    }
}

/// Lets the display catch up before one of its registers is used.
void GameBoy::syncDisplayFor(u8 ioRegister) {
    if (ioRegister == io::IF || (ioRegister >= io::LCDC && ioRegister <= io::WX) ||
        (ioRegister >= io::HDMA1 && ioRegister <= io::HDMA5) || (ioRegister >= io::BGPI && ioRegister <= io::OPRI)) {
        syncDisplay();
    }
}

u8 GameBoy::readIo(u8 ioRegister) {
    syncDisplayFor(ioRegister);
    const u8 value = ioRegisters[ioRegister];
    const auto amplitudes = [this](Channel high, Channel low) -> u8 {
        runApu(true);
        return (apu.active[high] ? apu.samples[high] << 4 : 0) | (apu.active[low] ? apu.samples[low] : 0);
    };

    switch (ioRegister) {
        case io::TMA:
        case io::LCDC:
        case io::SCY:
        case io::SCX:
        case io::LY:
        case io::LYC:
        case io::BGP:
        case io::OBP0:
        case io::OBP1:
        case io::WY:
        case io::WX:
        case io::SC:
        case io::SB:
        case io::DMA: return value;

        case io::IF: return value | 0xE0;
        case io::TAC: return value | 0xF8;
        case io::STAT: return value | 0x80;
        case io::DIV: return divCounter >> 8;
        case io::TIMA: return timaState == Tima::Reloading ? 0 : value;
        case io::JOYP:
            if (joypSwitchingDelay) [[unlikely]] return (value & ~0x30) | (joypSwitchValue & 0x30);
            return value;

        case io::PCM12: return isCgb() ? amplitudes(Square2, Square1) : 0xFF;
        case io::PCM34: return isCgb() ? amplitudes(Noise, Wave) : 0xFF;

        case io::BANK: return bootRomFinished ? 0xFF : 0xFE;
        case io::OPRI: return isCgb() ? value | 0xFE : 0xFF;
        case io::VBK: return isCgb() ? vramBank | 0xFE : 0xFF;
        // Todo: It seems that a CGB in DMG mode can access BGPI and OBPI, but not BGPD and OBPD?
        case io::BGPI:
        case io::OBPI: return isCgb() ? value | 0x40 : 0xFF;
        case io::BGPD:
        case io::OBPD:
            if ((!cgbMode && bootRomFinished) || palettesBlocked) return 0xFF;
            return paletteData(ioRegister == io::BGPD)[ioRegisters[ioRegister - 1] & 0x3F];
        case io::PSWX:
        case io::PSWY: return isCgb() ? value : 0xFF;
        case io::PGB: return isCgb() ? value | 0x8F : 0xFF;

        case io::HDMA5:
            if (!cgbMode) return 0xFF;
            return (hdmaOn || hdmaOnHblank ? 0 : 0x80) | ((hdmaStepsLeft - 1) & 0x7F);
        case io::SVBK:
        case io::PSW: return cgbMode ? value : 0xFF;
        case io::KEY1: return cgbMode ? (value & 0x7F) | (doubleSpeed ? 0xFE : 0x7E) : 0xFF;
        case io::RP:
            if (!cgbMode) return 0xFF;
            // You will read your own IR LED if it's on.
            return ((value & 0xC1) | 0x2E) & ((value & 0xC0) == 0xC0 && infraredInput ? ~2 : 0xFF);

        default: return isAudioRegister(ioRegister) ? readApu(ioRegister) : 0xFF;
    }
}

void GameBoy::writeIo(u8 ioRegister, u8 value) {
    syncDisplayFor(ioRegister);
    u8& target = ioRegisters[ioRegister];

    switch (ioRegister) {
        case io::IF:
        case io::SCX:
        case io::SCY:
        case io::BGP:
        case io::OBP0:
        case io::OBP1:
        case io::SB:
        case io::PSWX:
        case io::PSWY:
        case io::PSW:
        case io::PGB: target = value; break;

        // Display
        case io::WX:
            target = value;
            updateWxGlitch();
            break;
        case io::WY:
            target = value;
            wyCheckScheduled = true;
            break;
        case io::LYC: writeLyc(value); break;
        case io::LCDC: writeLcdc(value); break;
        case io::STAT: writeStat(value); break;
        case io::BGPI:
        case io::OBPI:
            if (isCgb()) target = value;
            break;
        case io::BGPD:
        case io::OBPD: writePalette(ioRegister, value); break;
        case io::OPRI:
            if ((!bootRomFinished || (ioRegisters[io::KEY0] & 8)) && isCgb()) {
                target = value;
                priorityByIndex = !(value & 1);
            } else if (cgbMode) {
                target = value;
            }
            break;

        // Timers
        case io::DIV:
            duringDivWrite = true;
            setDivCounter(0);
            duringDivWrite = false;
            // Reset the div state machine
            divState = 0;
            divCycles = 0;
            break;
        case io::TIMA:
            if (timaState != Tima::Reloaded) target = value;
            break;
        case io::TMA:
            target = value;
            if (timaState != Tima::Running) ioRegisters[io::TIMA] = value;
            break;
        case io::TAC:
            emulateTimerGlitch(target, value);
            target = value;
            break;

        // Connections
        case io::JOYP: selectKeys(value); break;
        case io::SC:
            /* TODO: What happens when starting a transfer during external clock?
               TODO: When a cable is connected, the clock of the other side affects "zombie" serial clocking */
            serialCount = 0;
            if (!cgbMode) value |= 2;
            if (serialMasterClock) serialMasterEdge();
            target = value | u8(~0x83);
            serialMask = cgbMode && (value & 2) ? 4 : 0x80;
            break;
        case io::RP:
            if (isCgb()) target = value;
            break;

        // Memory
        case io::BANK: bootRomFinished |= value & 1; break;
        case io::KEY0:
            if (isCgb() && !bootRomFinished) {
                cgbMode = !(value & 0xC);  // The real "contents" of this register aren't quite known yet.
                target = value;
            }
            break;
        case io::KEY1:
            if (cgbMode) target = value;
            break;
        case io::SVBK:
            if (cgbMode || (isCgb() && !bootRomFinished)) {
                ramBank = value & 0x7 ? value & 0x7 : 1;
                target = value | u8(~0x7);
            }
            break;
        case io::VBK:
            if (cgbMode) vramBank = value & 0x1;
            break;
        case io::DMA: startDma(value); break;
        case io::HDMA1:
        case io::HDMA2:
        case io::HDMA3:
        case io::HDMA4:
        case io::HDMA5: writeHdma(ioRegister, value); break;

        default:
            if (isAudioRegister(ioRegister)) writeApu(ioRegister, value);
            break;
    }
}

void GameBoy::writeLyc(u8 value) {
    // TODO: Probably completely wrong in double speed mode
    // TODO: This hack is disgusting
    if (displayState == LcdState::LastLineCompareZero && isCgb()) {
        lyForComparison = 153;
        updateStat();
        lyForComparison = 0;
    }

    ioRegisters[io::LYC] = value;

    /* These are the states when LY changes, let the display routine call updateStat for use
       so it correctly handles T-cycle accurate LYC writes */
    const bool changing = displayState == LcdState::LineStart || displayState == LcdState::VblankLineStart ||
                          displayState == LcdState::LastLineLyZero || displayState == LcdState::LastLineCompareOff;
    if (isCgb() && changing) return;

    // More hacks to make LYC write conflicts work
    if (displayState == LcdState::LastLineLy && isCgb()) {
        lyForComparison = 153;
        updateStat();
        lyForComparison = NoLine;
    } else {
        updateStat();
    }
}

void GameBoy::writeLcdc(u8 value) {
    const u8 old = ioRegisters[io::LCDC];
    if ((value & lcdc::Enable) && !(old & lcdc::Enable)) {
        // Trigger a vblank here so we don't exceed the length of a frame
        if (cyclesSinceVblank > 10 * LineLength) vblank(Vblank::Artificial);

        displayCycles = 0;
        displayState = LcdState::Start;
        doubleSpeedAlignment = 0;
        cyclesForLine = 0;
        firstFrame = true;
    } else if (!(value & lcdc::Enable) && (old & lcdc::Enable)) {
        // Sync after turning off LCD
        doubleSpeedAlignment = 0;
        lcdOff();
    }
    // Handle disabling objects while already fetching an object
    if (!isCgb() && (old & lcdc::Objects) && !(value & lcdc::Objects) && duringObjectFetch) {
        cyclesForLine += displayCycles / 2;
        displayCycles = 0;
        objectFetchAborted = true;
    }
    ioRegisters[io::LCDC] = value;
    wyCheckScheduled = true;
}

void GameBoy::writeStat(u8 value) {
    ioRegisters[io::STAT] = (ioRegisters[io::STAT] & 7) | (value & ~7) | 0x80;

    // Annoying edge timing case
    if (doubleSpeed && displayState == LcdState::OamSearch && oamSearchIndex == 0 && displayCycles == 0 &&
        (value & 0x20)) {
        modeForInterrupt = 2;
        updateStat();
        modeForInterrupt = NoMode;
    } else {
        updateStat();
    }
}

void GameBoy::writePalette(u8 ioRegister, u8 value) {
    /* Todo: Due to the behavior of a broken Game & Watch Gallery 2 ROM on a real CGB. A proper test ROM
       is required. */
    if (!cgbMode && bootRomFinished) return;

    u8& index = ioRegisters[ioRegister - 1];
    if (!palettesBlocked) {
        const bool background = ioRegister == io::BGPD;
        paletteData(background)[index & 0x3F] = value;
        updatePalette(background, index & 0x3F);
    }
    if (index & 0x80) index = (index + 1) | 0x80;
}

}  // namespace gb
