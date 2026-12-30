// Bus cycles, interrupts and sleep. What the instructions do is in instructions.cpp.
#include "gameboy.hpp"
#include "instructions.hpp"

namespace gb {

namespace {

/// What happens when the CPU writes a register while another component reads it.
enum class Conflict : u8 {
    ReadOld,   // Default behavior: the other component reads the old value
    ReadNew,   // It reads the new value
    WriteCpu,  // If the CPU and another component write at the same time, the CPU's value "wins"
    // Register specific values
    StatCgb,
    StatDmg,
    PaletteDmg,
    PaletteCgb,
    LcdcDmg,
    WxDmg,
    LcdcCgb,
    LcdcCgbDouble,
    StatCgbDouble,
    Nr10CgbDouble,
    ScxDmgAndCgbDouble,
};
using ConflictMap = std::array<Conflict, 0x80>;

constexpr ConflictMap cgbConflicts = [] {
    ConflictMap map{};
    map[io::LCDC] = Conflict::LcdcCgb;
    map[io::IF] = map[io::LYC] = map[io::WX] = Conflict::WriteCpu;
    map[io::STAT] = Conflict::StatCgb;
    map[io::BGP] = map[io::OBP0] = map[io::OBP1] = Conflict::PaletteCgb;
    return map;
}();

constexpr ConflictMap cgbDoubleConflicts = [] {
    ConflictMap map{};
    map[io::LCDC] = Conflict::LcdcCgbDouble;
    map[io::IF] = Conflict::WriteCpu;
    map[io::STAT] = Conflict::StatCgbDouble;
    map[io::NR10] = Conflict::Nr10CgbDouble;
    map[io::SCX] = Conflict::ScxDmgAndCgbDouble;
    return map;
}();

constexpr ConflictMap dmgConflicts = [] {
    ConflictMap map{};
    map[io::IF] = Conflict::WriteCpu;
    map[io::LCDC] = Conflict::LcdcDmg;
    map[io::SCY] = Conflict::ReadNew;
    map[io::STAT] = Conflict::StatDmg;
    map[io::BGP] = map[io::OBP0] = map[io::OBP1] = Conflict::PaletteDmg;
    map[io::WX] = Conflict::WxDmg;
    map[io::SCX] = Conflict::ScxDmgAndCgbDouble;
    return map;
}();

}  // namespace

u8 GameBoy::cycleRead(u16 address) {
    if (pendingCycles) advanceCycles(pendingCycles);
    addressBus = address;
    const u8 value = readMemory(address);
    pendingCycles = 4;
    return value;
}

/* A special case for IF during ISR, returns the old value of IF. */
/* TODO: Verify the timing, it might be wrong in cases where, in the same M cycle, IF
   is both read be the CPU, modified by the ISR, and modified by an actual interrupt.
   If this timing proves incorrect, the ISR emulation must be updated so IF reads are
   timed correctly. */
/* TODO: Does this affect the address bus? Verify. */
u8 GameBoy::cycleWriteIf(u8 value) {
    advanceCycles(pendingCycles);
    addressBus = 0xFF00 + io::IF;
    const u8 old = ioRegisters[io::IF] & 0x1F;
    writeMemory(0xFF00 + io::IF, value);
    pendingCycles = 4;
    return old;
}

void GameBoy::cycleWrite(u16 address, u8 value) {
    Conflict conflict = Conflict::ReadOld;
    if ((address & 0xFF80) == 0xFF00) {
        const ConflictMap& map = !isCgb() ? dmgConflicts : doubleSpeed ? cgbDoubleConflicts : cgbConflicts;
        conflict = map[address & 0x7F];
    }
    // Writes, and leaves the rest of the cycle for later.
    const auto write = [&](u8 written, unsigned left) {
        writeMemory(address, written);
        pendingCycles = left;
    };

    switch (conflict) {
        case Conflict::ReadOld:
            advanceCycles(pendingCycles);
            write(value, 4);
            break;

        case Conflict::ReadNew:
            advanceCycles(pendingCycles - 1);
            write(value, 5);
            break;

        case Conflict::WriteCpu:
            advanceCycles(pendingCycles + 1);
            write(value, 3);
            break;

        // The DMG STAT-write bug is basically the STAT register being read as FF for a single T-cycle
        case Conflict::StatDmg:
            advanceCycles(pendingCycles);
            syncDisplay();
            /* State 7 is the edge between HBlank and OAM mode, and it behaves a bit weird.
             The OAM interrupt seems to be blocked by HBlank interrupts in that case, despite
             the timing not making much sense for that.
             This is a hack to simulate this effect */
            writeMemory(address, displayState == LcdState::LineBeforeOam && (ioRegisters[io::STAT] & 0x28) == 0x08 ? 0xDF : 0xFF);
            advanceCycles(1);
            write(value, 3);
            break;

        case Conflict::StatCgb: {
            // Todo: Verify this with SCX adjustments
            // The LYC bit behaves differently
            const u8 old = ioRegisters[io::STAT];
            advanceCycles(pendingCycles);
            writeMemory(address, (old & 0x40) | (value & ~0x40));
            advanceCycles(1);
            write(value, 3);
            break;
        }

        case Conflict::StatCgbDouble: {
            const u8 old = ioRegisters[io::STAT];
            advanceCycles(pendingCycles);
            writeMemory(address, (value & ~8) | (old & 8));
            advanceCycles(1);
            write(value, 3);
            break;
        }

        /* There is some "time travel" going on with these two values, as it appears
           that there's some off-by-1-T-cycle timing issue in the PPU implementation.

           This is should be accurate for every measureable scenario, though. */

        case Conflict::PaletteDmg: {
            advanceCycles(pendingCycles - 2);
            const u8 old = readMemory(address);
            writeMemory(address, value | old);
            advanceCycles(1);
            write(value, 5);
            break;
        }

        case Conflict::PaletteCgb:
            advanceCycles(pendingCycles - 2);
            write(value, 6);
            break;

        case Conflict::LcdcDmg: {
            /* Similar to the palette registers, these interact directly with the LCD, so they appear to be affected by
               it. Both my DMG (B, blob) and Game Boy Light behave this way though.

               Additionally, LCDC.1 is very nasty because it is read both by the FIFO when popping pixels, and the
               object-fetching state machine, and both behave differently when it comes to access conflicts. Hacks ahead.
             */
            u8 old = readMemory(address);
            advanceCycles(pendingCycles - 2);
            syncDisplay();
            if (!(value & lcdc::Objects) && (positionInLine == 0 || duringObjectFetch)) old &= ~lcdc::Objects;

            writeMemory(address, old | (value & lcdc::Background));
            advanceCycles(1);
            writeMemory(address, value);

            if ((old & lcdc::Window) && !(value & lcdc::Window) && windowBeingFetched) noWindowPixelGlitch = true;
            pendingCycles = 5;
            break;
        }

        case Conflict::WxDmg:
            advanceCycles(pendingCycles);
            writeMemory(address, value);
            wxJustChanged = true;
            advanceCycles(1);
            wxJustChanged = false;
            pendingCycles = 3;
            break;

        case Conflict::LcdcCgb: {
            const u8 old = ioRegisters[io::LCDC];
            advanceCycles(pendingCycles);
            write(value, 4);
            if (~value & old & lcdc::TileSelect) {
                tileSelectGlitch = true;
                advanceCycles(1);
                tileSelectGlitch = false;
                pendingCycles = 3;
            }
            break;
        }

        case Conflict::LcdcCgbDouble: {
            constexpr u8 kept = lcdc::Background | lcdc::Enable;
            const u8 old = ioRegisters[io::LCDC];
            // TODO: Verify for CGB ≤ C for the background and object bits.
            advanceCycles(pendingCycles - 2);
            writeMemory(address, (value & ~kept) | (old & kept));
            // TODO: This condition is different from single speed mode. Why? What about odd modes?
            tileSelectGlitch = (value ^ old) & lcdc::TileSelect;
            advanceCycles(2);
            tileSelectGlitch = false;
            write(value, 4);
            break;
        }

        case Conflict::ScxDmgAndCgbDouble:
            advanceCycles(pendingCycles - 2);
            write(value, 6);
            break;

        case Conflict::Nr10CgbDouble:
            advanceCycles(pendingCycles - 1);
            advanceCycles(1);
            write(value, 4);
            break;
    }
    addressBus = address;
}

void GameBoy::cycleOamBug(u16 address) {
    if (pendingCycles) advanceCycles(pendingCycles);
    addressBus = address;
    triggerOamBug(address);  // Todo: test T-cycle timing
    pendingCycles = 4;
}

void GameBoy::flushPendingCycles() {
    if (pendingCycles) advanceCycles(pendingCycles);
    pendingCycles = 0;
}

void GameBoy::enterStopMode() {
    writeMemory(0xFF00 + io::DIV, 0);
    if (!ime) {          // TODO: I don't trust this if,
        divCycles = -4;  // Emulate the CPU-side DIV-reset signal being held
    }
    stopped = true;
    allowHdmaOnWake = ioRegisters[io::STAT] & 3;
    oamPpuBlocked = !oamReadBlocked;
    vramPpuBlocked = !vramReadBlocked;
    palettesPpuBlocked = !palettesBlocked;
}

void GameBoy::leaveStopMode() {
    stopped = false;
    if (hdmaOnHblank && (ioRegisters[io::STAT] & 3) == 0 && allowHdmaOnWake) hdmaOn = true;
    // TODO: verify this
    dmaCycles = 4;
    runDma();
    oamPpuBlocked = false;
    vramPpuBlocked = false;
    palettesPpuBlocked = false;
}

void GameBoy::leaveHalt() {
    halted = false;
    if (hdmaOnHblank && (ioRegisters[io::STAT] & 3) == 0 && allowHdmaOnWake) hdmaOn = true;
    // TODO: verify the timing!
    dmaCycles = 4;
    runDma();
    speedSwitchHaltCountdown = 0;
}

void GameBoy::callInterrupt() {
    leaveHalt();

    cycleRead(reg.pc++);
    cycleOamBug(reg.pc);
    reg.pc--;
    triggerOamBug(reg.sp);  // Todo: test T-cycle timing
    cycleNoAccess();

    cycleWrite(--reg.sp, reg.pc >> 8);
    u8 queue = interruptEnable;
    if (reg.sp == 0xFF00 + io::IF + 1) {
        reg.sp--;
        queue &= cycleWriteIf(reg.pc & 0xFF);
    } else {
        cycleWrite(--reg.sp, reg.pc & 0xFF);
        queue &= ioRegisters[io::IF] & 0x1F;
    }

    if (queue) {
        u8 interrupt = 0;
        while (!(queue & 1)) {
            queue >>= 1;
            interrupt++;
        }
        pendingCycles -= 2;
        flushPendingCycles();
        pendingCycles = 2;
        ioRegisters[io::IF] &= ~(1 << interrupt);
        reg.pc = interrupt * 8 + 0x40;
    } else {
        reg.pc = 0;
    }
    ime = false;
}

void GameBoy::runInstruction() {
    const u8 opcode = cycleRead(reg.pc++);
    if (hdmaOn) [[unlikely]] runHdma();
    if (tracing) [[unlikely]] host.instruction(reg.pc - 1, opcode);
    if (haltBug) [[unlikely]] {
        reg.pc--;
        haltBug = false;
    }
    instructions[opcode](*this, opcode);
}

void GameBoy::runCpu() {
    if (stopped) [[unlikely]] {
        advanceCycles(4);
        if ((ioRegisters[io::JOYP] & 0xF) != 0xF) {
            leaveStopMode();
            advanceCycles(8);
        }
        return;
    }

    if (halted && !isCgb() && !justHalted) advanceCycles(2);

    const u8 queue = interruptEnable & ioRegisters[io::IF] & 0x1F;

    if (halted) advanceCycles(isCgb() || justHalted ? 4 : 2);
    justHalted = false;

    const bool effectiveIme = ime;
    if (imeToggle) {
        ime = !ime;
        imeToggle = false;
    }

    if (halted && !effectiveIme && queue) {
        // Wake up from HALT mode without calling interrupt code.
        leaveHalt();
    } else if (effectiveIme && queue) [[unlikely]] {
        callInterrupt();
    } else if (!halted) {
        runInstruction();
    }

    flushPendingCycles();
}

}  // namespace gb
