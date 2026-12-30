// The clock: timers, the serial port, the infrared port, and what each of the other parts gets of the time.
#include "gameboy.hpp"

#include <algorithm>

namespace gb {

namespace {

constexpr std::array<unsigned, 4> tacTriggerBits{512, 8, 32, 128};

constexpr int InfraredNoise = 2048;
constexpr int InfraredDecay = 23000, InfraredDecayMax = InfraredDecay + InfraredNoise + InfraredDecay;
constexpr int InfraredWarmup = 32000, InfraredWarmupMax = InfraredWarmup + InfraredNoise;

}  // namespace

u16 GameBoy::infraredNoise() const {
    u16 noise = ((9 + divCounter) * 127) ^ (displayCycles * 137);
    noise >>= 3;
    return noise % InfraredNoise;
}

void GameBoy::runInfrared(u32 cycles) {
    if (!cgbMode) return;
    const bool sensing = (ioRegisters[io::RP] & 0xC0) == 0xC0;

    bool input = ioRegisters[io::RP] & 1;
    if (sensing) {
        infraredWarmup = std::min<i32>(infraredWarmup + cycles, InfraredWarmupMax);
    } else {
        infraredWarmup = std::max<i32>(infraredWarmup - cycles, 0);
        input = false;
    }

    if (infraredWarmup < InfraredWarmup) {
        input = false;  // Not ready to sense yet
    } else if (infraredWarmup != InfraredWarmupMax) {
        input &= infraredNoise() < infraredWarmup - InfraredWarmup;
    }

    if (input) {
        infraredDecay = std::min<i32>(infraredDecay + cycles, InfraredDecayMax);
    } else {
        infraredDecay = std::max<i32>(infraredDecay - cycles, 0);
    }

    if (infraredDecay >= InfraredDecay && infraredDecay < InfraredDecay + InfraredNoise) {
        input &= infraredNoise() > infraredDecay - InfraredDecay;
    } else if (infraredDecay >= InfraredDecay + InfraredNoise) {
        input = false;
    }

    infraredInput = input;
}

void GameBoy::advanceTimaState() {
    if (timaState == Tima::Reloaded) {
        timaState = Tima::Running;
    } else if (timaState == Tima::Reloading) {
        ioRegisters[io::IF] |= 4;
        timaState = Tima::Reloaded;
    }
}

void GameBoy::increaseTima() {
    ioRegisters[io::TIMA]++;
    if (ioRegisters[io::TIMA] == 0) {
        ioRegisters[io::TIMA] = ioRegisters[io::TMA];
        timaState = Tima::Reloading;
    }
}

void GameBoy::serialMasterEdge() {
    serialMasterClock = !serialMasterClock;
    if (serialMasterClock || (ioRegisters[io::SC] & 0x81) != 0x81) return;

    serialCount++;
    if (serialCount == 8) {
        serialCount = 0;
        ioRegisters[io::SC] &= ~0x80;
        ioRegisters[io::IF] |= 8;
    }
    // Nothing is connected: only ones come in.
    ioRegisters[io::SB] = (ioRegisters[io::SB] << 1) | 1;
}

void GameBoy::setDivCounter(u16 value) {
    // TIMA increases when a specific high-bit becomes a low-bit.
    const u16 triggers = divCounter & ~value;
    if ((ioRegisters[io::TAC] & 4) && (triggers & tacTriggerBits[ioRegisters[io::TAC] & 3])) increaseTima();

    if (triggers & serialMask) [[unlikely]] serialMasterEdge();

    // TODO: Can switching to double speed mode trigger an event?
    const u16 apuBit = doubleSpeed ? 0x2000 : 0x1000;
    if (triggers & apuBit) [[unlikely]] {
        apuDivEvent();
    } else if (~divCounter & value & apuBit) [[unlikely]] {
        apuDivSecondaryEvent();
    }
    divCounter = value;
}

void GameBoy::runTimers(u8 cycles) {
    const auto advanceApu = [this] {
        const unsigned shift = doubleSpeed ? 0 : 1;
        apu.cycles += 1 << shift;
        output.sampleCycles += (output.sampleRate << shift) << 1;
    };
    if (stopped) {
        if (isCgb()) {
            advanceApu();
        } else {
            output.sampleCycles += (output.sampleRate << (doubleSpeed ? 0 : 1)) << 1;
        }
        return;
    }

    divCycles += cycles;
    if (divCycles <= 0) return;

    if (divState == 0) {
        divState = 1;
        divCycles -= 3;
    }
    while (divCycles > 0) {
        // Of a round, what comes after the wait runs first here.
        if (divState == 2 && apu.pendingEnvelopeTick) [[unlikely]] delayedEnvelopeTick();
        advanceTimaState();
        setDivCounter(divCounter + 4);
        advanceApu();
        divState = 2;
        divCycles -= 4;
    }
}

void GameBoy::advanceCycles(u8 cycles) {
    if (speedSwitchCountdown) [[unlikely]] {
        if (speedSwitchCountdown == cycles) {
            doubleSpeed = !doubleSpeed;
            speedSwitchCountdown = 0;
        } else if (speedSwitchCountdown > cycles) {
            speedSwitchCountdown -= cycles;
        } else {
            const u8 before = speedSwitchCountdown;
            cycles -= before;
            speedSwitchCountdown = 0;
            advanceCycles(before);
            doubleSpeed = !doubleSpeed;
        }
    }

    // Affected by speed boost
    dmaCycles = cycles;

    runTimers(cycles);

    if (speedSwitchHaltCountdown) [[unlikely]] {
        speedSwitchHaltCountdown -= cycles;
        if (speedSwitchHaltCountdown <= 0) {
            speedSwitchHaltCountdown = 0;
            halted = false;
        }
    }

    if (speedSwitchFreeze) {
        if (speedSwitchFreeze >= cycles) {
            speedSwitchFreeze -= cycles;
            return;
        }
        cycles -= speedSwitchFreeze;
        speedSwitchFreeze = 0;
    }

    if (!doubleSpeed) cycles <<= 1;

    // Not affected by speed boost
    if (ioRegisters[io::LCDC] & lcdc::Enable) [[likely]] doubleSpeedAlignment += cycles;
    cyclesSinceRun += cycles;

    if (dataBusDecay) [[unlikely]] {
        if (dataBusDecay <= cycles) {
            dataBusDecay = 0;
            dataBus = 0xFF;
        } else {
            dataBusDecay -= cycles;
        }
    }

    runJoypad(cycles);
    if (apuIsDue(apu.cycles)) runApu(false);
    runDisplay(cycles, false);
    if (!stopped) runDma();  // TODO: Verify what happens in STOP mode
    runInfrared(cycles);
}

/*
   This glitch is based on the expected results of mooneye-gb rapid_toggle test.
   This glitch happens because how TIMA is increased, see setDivCounter.
   According to GiiBiiAdvance, GBC's behavior is different, but this was not tested or implemented.
*/
void GameBoy::emulateTimerGlitch(u8 oldTac, u8 newTac) {
    // Glitch only happens when old_tac is enabled.
    if (!(oldTac & 4)) return;

    const unsigned oldClocks = tacTriggerBits[oldTac & 3];
    const unsigned newClocks = tacTriggerBits[newTac & 3];

    // The bit used for overflow testing must have been 1
    if (divCounter & oldClocks) {
        // And now either the timer must be disabled, or the new bit used for overflow testing be 0.
        if (!(newTac & 4) || !(divCounter & newClocks)) increaseTima();
    }
}

}  // namespace gb
