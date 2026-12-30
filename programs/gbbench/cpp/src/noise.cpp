// The shift register of the noise channel, and what writing its control register does to it.
#include "gameboy.hpp"

namespace gb {

void GameBoy::updateNoiseSample(unsigned cyclesOffset) {
    apu.noise.lfsrSample = apu.noise.lfsr & 1;
    if (apu.active[Noise]) updateSample(Noise, apu.noise.lfsrSample ? apu.noise.volume : 0, cyclesOffset);
}

void GameBoy::shiftLfsr(unsigned cyclesOffset, bool feedback) {
    NoiseChannel& noise = apu.noise;
    noise.bit7BeforeStep = noise.lfsr & 0x80;
    noise.lfsr >>= 1;
    // The second is not redundant, it's relevant when switching LFSR widths
    if (feedback) noise.lfsr |= noise.highBits();
    else noise.lfsr &= ~noise.highBits();

    updateNoiseSample(cyclesOffset);
    noise.steppedInNarrow = noise.narrow;
}

void GameBoy::stepLfsr(unsigned cyclesOffset) {
    /* Some NR43 corruptions model partial/subcycle shifts, rather than a normal
       clock edge. Retain their instantaneous-feedback approximation. */
    shiftLfsr(cyclesOffset, apu.noise.feedback());
}

void GameBoy::clockLfsr(unsigned cyclesOffset) {
    /* TODO: only measured on one DMG (CPU revision unconfirmed); feedback latching,
       including its reset and NR43 edges, is assumed shared by all pre-CGB models. */
    shiftLfsr(cyclesOffset, isCgb() ? apu.noise.feedback() : apu.noise.feedbackLatch);
}

void GameBoy::prepareNoiseStart() {
    /*
     TODO: When restarting a channel right after starting it, before it has the chance to tick the counter, things
     behave differently. Only certain behaviors of this edge case are emulated.
    */
    NoiseChannel& noise = apu.noise;
    const u8 control = ioRegisters[io::NR43];
    const bool active = apu.active[Noise];
    const u8 phase = noise.alignment & 3;
    if (!isCgb()) noise.feedbackLatch = false;

    noise.counterActive = ioRegisters[io::NR42] & 0xF8;  // Resets on APU off and DAC disable
    const bool wasStartedWithDacDisabled = noise.startedWithDacDisabled;
    noise.startedWithDacDisabled = !noise.counterActive;
    const bool wasBackgroundCounting = noise.backgroundCounterActive;
    noise.backgroundCounterActive = true;

    unsigned divisor = control & 0x07;
    bool instantStep = false;
    bool divisorGlitch = false;

    if (divisor > 1 && noise.counterCountdown == 1) {
        noise.tickCounter();
    } else if (noise.counterCountdown == 2 && phase == 0 && active) {
        if (divisor == 0) {
            divisor = 8;
        } else if (divisor == 1) {
            divisorGlitch = !noise.didStepCounter;
            const u16 mask = 1 << (control >> 4);
            const bool oldBit = noise.counter & mask;
            noise.tickCounter();
            instantStep = (noise.counter & mask) && !oldBit;
        }
    }

    u8& countdown = noise.counterCountdown;
    countdown = divisor * 4 + 6;
    if (divisor == 0) {
        if (phase & 1) countdown += isCgb() && wasBackgroundCounting ? -1 : 1;
    } else if (phase == 3) {
        countdown += divisor == 1 && !active ? 1 : -3;
    } else if (phase == 1) {
        countdown -= divisor == 1 && active ? 5 : 1;
    } else if (phase == 2) {
        countdown -= 2;
    } else if (divisor > 1 || (active && !(control & 0xf0))) {  // TODO: This quirk seems way too specific
        countdown -= 4;
    }

    // Background counting glitches
    // TODO: Double speed mode not tested
    if (divisor > 1) {
        if (!noise.counterActive && phase == 0) countdown += 4;
    } else if (wasBackgroundCounting && !active && phase == 0) {
        if (divisor == 1) countdown -= 4;
        else if (wasStartedWithDacDisabled) countdown += 28;  // TODO: Why is it different?
    }

    if (divisorGlitch) countdown -= 4;

    /* TODO: I have no clue where this number comes from, but this number is confirmed for this edge case even for
             side LFSR, despite being seemingly arbitrary. */
    noise.lfsr = !divisor && active && phase == 3 ? 0x0055 : 0;
    if (instantStep) stepLfsr(0);
}

void GameBoy::writeNr43(u8 value) {
    NoiseChannel& noise = apu.noise;
    if (noise.countdownReloaded) {
        static constexpr std::array<u8, 4> cgbDelays{2, 1, 0, 3}, dmgDelays{2, 1, 4, 3};
        const u8 divisor = (value & 0x07) << 2;
        noise.counterCountdown = divisor ? divisor + (isCgb() ? cgbDelays : dmgDelays)[noise.alignment & 3] : 2;
    }
    if (!isCgb()) {
        // TODO: CGB≤C (and DMG) have various unemulated quirks when you write to NR43 just as the counter reloads
        if (noise.countdownReloaded) {
            const u8 old = ioRegisters[io::NR43];
            const auto bit = [](u16 counter, unsigned at) { return ((counter >> at) & 1) != 0; };
            const u16 previous = (noise.counter - 1) & 0x3FFF;
            if (!bit(noise.counter, old >> 4) && bit(noise.counter, value >> 4) && bit(noise.counter, 7) &&
                bit(previous, old >> 4) && !bit(previous, value >> 4) && bit(previous, 7)) {
                stepLfsr(0);
            }
        }
        selectNoiseClock(0xff);
    }
    selectNoiseClock(value);
}

/*
    NR43 writes cause glitch signals to the LFSR. They are often non-deterministic, and
    they're revision and instance specific.  This implementation is trying to emulate a
    simplified and deterministic "variant" of specific instances of revisions I own.

    For more details:
    https://github.com/LIJI32/SameBoy/issues/397#issuecomment-3733625631

    TODO: Non-determinism aside, this is currently only 100% accurate in CGB-E mode, where
    my specific CGB-E is currently emulated.

    Due to FF-write glitches in pre-CGB-D revisions, all writes (even no-change writes) go
    through 3 intermediate values by definition. Also, the effective counter value used is
    ORed with the next (or previous, timing needs to be verified) value.
*/
void GameBoy::selectNoiseClock(u8 value) {
    NoiseChannel& noise = apu.noise;
    const bool oldNarrow = noise.narrow;
    noise.narrow = value & 8;
    const u8 old = ioRegisters[io::NR43];
    ioRegisters[io::NR43] = value;

    if ((old & 0xF0) == (value & 0xF0)) return;

    u16 counter = noise.counter;
    if (!isCgb() && noise.countdownReloaded) counter |= (counter - 1) & 0x3FFF;

    const u8 between = (old & 0x7F) | (value & 0x80);
    const bool oldBit = (counter >> (old >> 4)) & 1;
    const bool glitchBit = (counter >> (between >> 4)) & 1;
    const bool newBit = (counter >> (value >> 4)) & 1;

    /* The selector follows old -> glitch -> new (including the pre-CGB-D FF
       write). Capture feedback in clock order around the existing mutations.
       Subcycle corruption/extra-step paths below remain approximations. */
    if (!isCgb() && oldBit && !glitchBit) noise.feedbackLatch = noise.feedback();

    if (oldBit == newBit && newBit != glitchBit) {
        /* Glitching write.  Has two categories,  both have  non-deterministic
           variants. These are the most common variants of the two categories,
           which are deterministic. */
        if (newBit) {
            if (isCgb()) corruptLfsr(value, old, oldNarrow);
        } else {
            if (isCgb()) corruptLfsrFalling(value, old);
            else clockLfsr(0);
        }
    } else if (!oldBit && newBit) {
        if (isCgb()) {
            stepLfsr(0);
        } else {
            noise.narrow = true;
            clockLfsr(0);
            noise.narrow = value & 8;
            // No clue why that specific bit is tested
            if ((value & 0xf0) <= 0x20 && glitchBit && !(counter & 8)) {
                // Non-deterministic, not fully tested for revision differences and wide mode
                // Step twice?
                stepLfsr(0);
                noise.lfsr &= ~noise.highBits();
                noise.lfsr |= (noise.lfsr & (noise.highBits() >> 1)) << 1;
            }
        }
    } else if (!isCgb()) {
        // No clue why that specific bit is tested
        if ((value & 0xf0) <= 0x20 && !glitchBit && !newBit && !oldBit && (counter & 8)) stepLfsr(0);  // Step twice?
    }

    if (!isCgb() && glitchBit && !newBit) noise.feedbackLatch = noise.feedback();
}

/// Category 1: the clock was high, went low and is high again.
void GameBoy::corruptLfsr(u8 value, u8 old, bool oldNarrow) {
    NoiseChannel& noise = apu.noise;
    if (!(value & 0x80)) {
        stepLfsr(0);
        return;
    }

    // Only happens under this odd condition
    const u8 t1 = (old >> 4) & 7;
    const u8 t2 = (value >> 4) & 7;
    if ((t1 ^ 7) + t2 <= 7 && !((t1 ^ 7) & t2)) return;

    // Copy bit 8 to bit 7
    noise.lfsr = (noise.lfsr & ~0x80) | ((noise.lfsr >> 1) & 0x80);

    // All specific cases have non-deterministic behaviors involved
    if ((t1 == 0 || t1 == 4) && t2 == 3) {
        noise.lfsr &= (noise.lfsr >> 1) | 0x545;
        updateNoiseSample(0);
    } else if (t1 == 2 && t2 == 3) {
        u16 mask = 0x555;
        if ((noise.lfsr & 0xC) == 0xC) mask |= 8;
        if ((noise.lfsr & 0xC00) == 0xC00) mask |= 0x800;
        noise.lfsr &= (noise.lfsr >> 1) | mask;
        updateNoiseSample(0);
    }
    if (!noise.narrow && oldNarrow && noise.steppedInNarrow) {
        // TODO: Behaves weirder in non-deterministic t1 == 0/4 scenarios?
        if (noise.bit7BeforeStep) noise.lfsr |= 0x40;
        else noise.lfsr &= ~0x40;
    }
    noise.lfsr |= noise.highBits();
    noise.steppedInNarrow = noise.narrow;  // TODO: verify
}

/// Category 2: the clock was low, went high and is low again.
void GameBoy::corruptLfsrFalling(u8 value, u8 old) {
    // Rows are the old shift, columns the new one from 8 on.
    static constexpr std::array<std::array<u8, 8>, 8> glitches{{
        // 8  9  A  B  C  D
        {0, 0, 4, 2, 2, 2},  // 0
        {0, 0, 2, 4, 2, 2},  // 1
        {1, 2, 0, 1, 5, 3},  // 2
        {0, 0, 0, 0, 2, 2},  // 3
        {0, 2, 2, 2, 0, 0},  // 4
        {6, 0, 2, 2, 0, 0},  // 5
    }};

    /* The following transitions are a bit non-deterministic:
     2 -> 8, 0 -> A, 2 -> C */
    NoiseChannel& noise = apu.noise;
    const u16 previous = noise.lfsr;
    const u8 glitch = value & 0x80 ? glitches[(old >> 4) & 7][(value >> 4) & 7] : 0;
    switch (glitch) {
        case 1:  // Step, followed by bit 1 &= bit 0
        case 6:  // Variant of type 1: LFSR bit - 1 glitched by LFSR bit, LFSR bit - 2, and bit 0
            stepLfsr(0);
            if (glitch == 6) {
                // TODO: Verify wide mode
                if ((noise.narrow && (noise.lfsr & 0x71) == 0x20) || (noise.lfsr & 0x71) == 0x61) {
                    noise.lfsr &= ~0x20;
                }
                if ((noise.lfsr & 0x7001) == 0x2000 || (noise.lfsr & 0x7001) == 0x6001) noise.lfsr &= ~0x2000;
            }
            if ((noise.lfsr & 0x3) == 2) noise.lfsr &= ~2;
            break;

        case 2:  // Step, bitwise AND with previous, except for bit 0
            stepLfsr(0);
            noise.lfsr &= previous | 1;
            break;

        case 5:
            /* Non deterministic variant of type 3:
               The LFSR is unset if bit 0 & 1 are 0b10.
               Bit 3 is complex and non-deterministic (TODO: wide mode) */
            if ((noise.lfsr & 0x3) == 2) noise.lfsr &= ~noise.highBits();
            if ((noise.lfsr & 0x19) == 8) noise.lfsr &= ~8;
            [[fallthrough]];

        case 3:  // No step, bit 0 = bit 1, some other bits have AND glitches with next
            noise.lfsr = (noise.lfsr & ~1) | ((noise.lfsr >> 1) & 1);
            updateNoiseSample(0);
            noise.steppedInNarrow = noise.narrow;  // TODO: verify
            break;

        case 4:  // Step, bit 1 &= bit 0, LFSR bit -1 &= LFSR bit
            stepLfsr(0);
            noise.lfsr &= previous | (noise.narrow ? ~0x2022 : ~0x2002);
            break;

        default:  // No glitch, plain step
            stepLfsr(0);
            break;
    }
}

}  // namespace gb
