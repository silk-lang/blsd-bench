// The registers of the audio unit.
#include "gameboy.hpp"

#include <algorithm>

namespace gb {

namespace {

/// The bits that always read as ones, from NR10 on.
constexpr std::array<u8, io::WAV_END - io::NR10 + 1> readMasks{
    // NRX0 NRX1  NRX2  NRX3  NRX4
    0x80, 0x3F, 0x00, 0xFF, 0xBF,  // NR1X
    0xFF, 0x3F, 0x00, 0xFF, 0xBF,  // NR2X
    0x7F, 0xFF, 0x9F, 0xFF, 0xBF,  // NR3X
    0xFF, 0xFF, 0x00, 0x00, 0xBF,  // NR4X
    0x00, 0x00, 0x70, 0xFF, 0xFF,  // NR5X
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,  // Unused, and then the wave RAM
};

}  // namespace

void GameBoy::startApu() {
    apu = Apu{};
    apu.enabled = true;
    apu.lfDiv = 1;
    apu.wave.shift = 4;
    /* APU glitch: When turning the APU on while DIV's bit 4 (or 5 in double speed mode) is on,
       the first DIV/APU event is skipped. */
    if (divCounter & (doubleSpeed ? 0x2000 : 0x1000)) {
        apu.skipDivEvent = Apu::SkipDivEvent::Skip;
        apu.divDivider = 1;
    }
    for (SquareChannel& square : apu.square) square.sampleCountdown = 0xFFFF;
}

u8 GameBoy::readApu(u8 ioRegister) {
    runApu(true);
    if (ioRegister == io::NR52) {
        u8 value = apu.enabled ? 0xF0 : 0x70;
        for (unsigned i = 0; i < Channels; i++) value |= apu.active[i] << i;
        return value;
    }
    if (ioRegister >= io::WAV_START && apu.active[Wave]) {
        if (!isCgb() && !apu.wave.justRead) return 0xFF;
        ioRegister = io::WAV_START + apu.wave.sampleIndex / 2;
    }
    return ioRegisters[ioRegister] | readMasks[ioRegister - io::NR10];
}

void GameBoy::writeApu(u8 ioRegister, u8 value) {
    runApu(true);
    if (!apu.enabled && ioRegister != io::NR52 && ioRegister < io::WAV_START) {
        const bool length = ioRegister == io::NR11 || ioRegister == io::NR21 || ioRegister == io::NR31 ||
                            ioRegister == io::NR41;
        if (isCgb() || !length) return;
    }

    if (ioRegister >= io::WAV_START && apu.active[Wave]) {
        if (!isCgb() && !apu.wave.justRead) return;
        ioRegister = io::WAV_START + apu.wave.sampleIndex / 2;
    }

    const auto anyDac = [this] {
        return dacEnabled(Square1) || dacEnabled(Square2) || dacEnabled(Wave) || dacEnabled(Noise);
    };
    const bool controlsDac =
        ioRegister == io::NR12 || ioRegister == io::NR22 || ioRegister == io::NR30 || ioRegister == io::NR42;
    const bool reconnectDac = !isCgb() && controlsDac && !anyDac();

    switch (ioRegister) {
        case io::NR50:
        case io::NR51:
            ioRegisters[ioRegister] = value;
            /* These affect the output of all 4 channels (but not the output of the PCM registers).
               A disabled DAC retains its sample during discharge. Do not
               overwrite that value to invalidate the mixer output. */
            for (unsigned i = Channels; i--;) outputSample(i, apu.samples[i], 0);
            break;
        case io::NR52: writeNr52(value); break;

        // Square channels
        case io::NR10: writeNr10(value); break;
        case io::NR11:
        case io::NR21:
            apu.square[ioRegister == io::NR21].pulseLength = 0x40 - (value & 0x3F);
            if (!apu.enabled) value &= 0x3F;
            break;
        case io::NR12: writeSquareEnvelope(Square1, value); break;
        case io::NR22: writeSquareEnvelope(Square2, value); break;
        case io::NR13:
        case io::NR23: {
            SquareChannel& square = apu.square[ioRegister == io::NR23];
            square.sampleLength = (square.sampleLength & ~0xFF) | value;
            if (square.justReloaded) square.reload();
            break;
        }
        case io::NR14: writeSquareStart(Square1, value); break;
        case io::NR24: writeSquareStart(Square2, value); break;

        // Wave channel
        case io::NR30: writeNr30(value); break;
        case io::NR31: apu.wave.pulseLength = 0x100 - value; break;
        case io::NR32: {
            static constexpr std::array<u8, 4> shifts{4, 0, 1, 2};
            apu.wave.shift = shifts[(value >> 5) & 3];
            if (apu.active[Wave]) updateWaveSample(0);
            break;
        }
        case io::NR33:
            apu.wave.sampleLength = (apu.wave.sampleLength & ~0xFF) | value;
            // Just reloaded countdown
            // TODO: not verified with a test ROM yet
            if (apu.wave.buggedReadCountdown == 1) apu.wave.sampleCountdown = apu.wave.sampleLength ^ 0x7FF;
            break;
        case io::NR34: writeNr34(value); break;

        // Noise channel
        case io::NR41: apu.noise.pulseLength = 0x40 - (value & 0x3F); break;
        case io::NR42: writeNr42(value); break;
        case io::NR43: writeNr43(value); break;
        case io::NR44: writeNr44(value); break;
    }
    ioRegisters[ioRegister] = value;

    if (reconnectDac) {
        /* Reconnect the full DAC level to the held coupling capacitor. Starting
           an attack ramp against its old charge creates a false negative pulse.
           TODO: only measured on one DMG (CPU revision unconfirmed);
           assumed shared by all pre-CGB models. */
        for (unsigned i = 0; i < Channels; i++) {
            if (dacEnabled(i)) output.discharge[i] = 1;
        }
    }
}

void GameBoy::writeNr52(u8 value) {
    const bool on = value & 0x80;
    const std::array<u8, Channels> lengths{u8(apu.square[0].pulseLength), u8(apu.square[1].pulseLength),
                                           u8(apu.wave.pulseLength), u8(apu.noise.pulseLength)};
    if (on && !apu.enabled) {
        startApu();
    } else if (!on && apu.enabled) {
        for (unsigned i = Channels; i--;) updateSample(i, 0, 0);
        apu = Apu{};
        std::fill(&ioRegisters[io::NR10], &ioRegisters[io::WAV_START], 0);
    }

    // They survive on a DMG, as bytes.
    if (!isCgb() && on) {
        apu.square[0].pulseLength = lengths[Square1];
        apu.square[1].pulseLength = lengths[Square2];
        apu.wave.pulseLength = lengths[Wave];
        apu.noise.pulseLength = lengths[Noise];
    }
}

// The sweep.

void GameBoy::writeNr10(u8 value) {
    auto& sweep = apu.sweep;
    if (sweep.calculateCountdown || sweep.reloadTimer) [[unlikely]] writeNr10Glitch(value);
    const bool oldNegate = !isCgb() || (ioRegisters[io::NR10] & 8);
    ioRegisters[io::NR10] = value;
    if (sweep.shadowLength + sweep.completedAddend + oldNegate > 0x7FF && !(value & 8)) expire(Square1);
    triggerSweepCalculation();
}

void GameBoy::writeNr10Glitch(u8 value) {
    // TODO: Check all of these in APU odd mode
    auto& sweep = apu.sweep;
    const u8 oldShift = ioRegisters[io::NR10] & 7;
    if (!isCgb()) {
        if (sweep.reloadTimer > 1 || (sweep.reloadTimer == 1 && !apu.lfDiv)) return;
        if (sweep.calculateCountdown && !oldShift && apu.lfDiv) {
            sweep.calculateCountdown--;
            // No clue why 1 is a special case here
            if (sweep.calculateCountdown <= 1) {
                sweep.calculateCountdown = 0;
                sweepCalculationDone(0);
            }
        }
        return;
    }

    if (sweep.reloadTimer == 2) {
        // Countdown just reloaded, re-reload it
        // TODO: How does this affect actual frequency calculation?
        sweep.calculateCountdown = value & 0x7;
        if (!sweep.calculateCountdown) sweep.reloadTimer = 0;
    }
    // TODO: Another odd glitch? Ditto
    if ((value & 7) && !oldShift && !apu.lfDiv && sweep.calculateCountdown > 1) sweep.calculateCountdown--;
}

void GameBoy::startSweep(bool wasActive) {
    auto& sweep = apu.sweep;
    const u8 control = ioRegisters[io::NR10];
    sweep.instantCalculationDone = false;
    sweep.shadowLength = 0;
    sweep.completedAddend = 0;
    if (control & 7) {
        // APU bug: if shift is nonzero, overflow check also occurs on trigger
        sweep.calculateCountdown = control & 7;
        sweep.reloadTimer = (!isCgb() && !apu.lfDiv ? 3 : 2) + (wasActive ? 0 : 1);
        sweep.unshifted = false;
        sweep.addend = apu.square[0].sampleLength >> (control & 7);
    } else {
        sweep.addend = 0;
    }
    sweep.restartHold = 2 - apu.lfDiv + (isCgb() ? 2 : 0);
    sweep.countdown = ((control >> 4) & 7) ^ 7;
}

// Volumes.

namespace {

void applyVolumeChange(u8& volume, u8 value, u8 oldValue, u8& countdown, EnvelopeClock& clock) {
    if (clock.clock) countdown = value & 7;
    bool shouldTick = (value & 7) && !(oldValue & 7) && !clock.locked;
    if ((value & 0xF) == 8 && (oldValue & 0xF) == 8 && !clock.locked) shouldTick = true;

    if ((value ^ oldValue) & 8) {
        // The weird and over-the-top way clocks for this counter are connected cause
        // some weird ways for it to invert
        if (value & 8) {
            volume = !(oldValue & 7) && !clock.locked ? volume ^ 0xF : (0xE - volume) & 0xF;
            shouldTick = false;  // Somehow prevents ticking?
        } else {
            volume = (0x10 - volume) & 0xF;
        }
    }
    if (shouldTick) volume = (volume + (value & 8 ? 1 : -1)) & 0xF;
    else if (!(value & 7) && clock.clock) clock.stop();
}

}  // namespace

/// A write to NRx2 while the channel plays.
void GameBoy::changeVolume(u8& volume, u8 value, u8 oldValue, u8& countdown, EnvelopeClock& clock) {
    /* Note: on pre-CGB models *some* of these are non-deterministic. Specifically,
       $x0 writes seem to be  non-deterministic while  $x8 always work as expected.
       I suspect writes to/from $xF are guaranteed to be deterministic. */
    if (isCgb()) {
        applyVolumeChange(volume, value, oldValue, countdown, clock);
    } else {
        applyVolumeChange(volume, 0xFF, oldValue, countdown, clock);
        applyVolumeChange(volume, value, 0xFF, countdown, clock);
    }
}

void GameBoy::writeSquareEnvelope(unsigned channel, u8 value) {
    SquareChannel& square = apu.square[channel];
    u8& current = ioRegisters[channel == Square1 ? io::NR12 : io::NR22];
    if ((value & 0xF8) == 0) {
        // This disables the DAC
        current = value;
        square.clockActive = false;
        expire(channel);
    } else if (apu.active[channel]) {
        changeVolume(square.volume, value, current, square.volumeCountdown, square.envelope);
        updateSquareSample(channel, 0);
    }
}

void GameBoy::writeNr42(u8 value) {
    NoiseChannel& noise = apu.noise;
    u8& current = ioRegisters[io::NR42];
    if ((value & 0xF8) == 0) {
        // This disables the DAC
        if (apu.active[Noise] && (ioRegisters[io::NR43] & 7)) {
            if (noise.counterCountdown <= 2) noise.counter++;
            noise.backgroundCounterActive = false;
        }
        /* DMG retains its phase but stops counting even after length
           expiry. Only a trigger, not DAC enable, restarts this gate. */
        if (!isCgb()) noise.backgroundCounterActive = false;

        current = value;
        expire(Noise);
        noise.counterActive = false;
    } else if (apu.active[Noise]) {
        changeVolume(noise.volume, value, current, noise.volumeCountdown, noise.envelope);
        updateSample(Noise, noise.lfsrSample ? noise.volume : 0, 0);
    }
}

// Starting the channels.

/// The rest of a write to NRx4, whose bit 6 turns the length on.
void GameBoy::enableLength(unsigned channel, u8 value, u16& length, bool& enabled, u16 whole) {
    // APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once.
    if ((value & 0x40) && !enabled && (apu.divDivider & 1) && length) {
        length--;
        if (length == 0) {
            if (value & 0x80) length = whole - 1;
            else expire(channel);
        }
    }
    enabled = value & 0x40;
}

void GameBoy::writeSquareStart(unsigned channel, u8 value) {
    SquareChannel& square = apu.square[channel];
    const u8 old = ioRegisters[channel == Square1 ? io::NR14 : io::NR24];
    /* TODO: When the sample length changes right before being updated from ≥$700 to <$700, the countdown
             should change to the old length, but the current sample should not change. Because our write
             timing isn't accurate to the T-cycle, we hack around it by stepping the sample index backwards. */
    if (!(value & 0x80) && apu.active[channel] && (old & 7) == 7 && (value & 7) != 7) {
        if ((isCgb() || (square.sampleCountdown & 1)) && square.didTick &&
            square.sampleCountdown >> 1 == (square.sampleLength ^ 0x7FF)) {
            square.sampleIndex = (square.sampleIndex - 1) & 7;
            square.sampleSuppressed = false;
        }
    }

    const u16 oldLength = square.sampleLength;
    square.sampleLength = (square.sampleLength & 0xFF) | ((value & 7) << 8);
    if (square.justReloaded) square.reload();
    if (value & 0x80) startSquare(channel, value, oldLength);
    enableLength(channel, value, square.pulseLength, square.lengthEnabled, 0x40);
}

void GameBoy::startSquare(unsigned channel, u8 value, u16 oldLength) {
    SquareChannel& square = apu.square[channel];
    const u8 envelope = envelopeRegister(channel);
    const bool wasActive = apu.active[channel];
    square.clockActive = (envelope & 0xF8) != 0;
    /* Current sample index remains unchanged when restarting channels 1 or 2. It is only reset by
       turning the APU off. */
    square.envelope.locked = false;
    square.envelope.clock = false;
    square.didTick = false;

    // The first bit that is not in the new length
    const auto phantomStep = [&](int countdown) {
        return isCgb() && !(value & 4) && !(((countdown - square.delay) / 2) & 0x400);
    };
    bool forceUnsuppressed = false;
    if (!wasActive) {
        if (phantomStep(square.sampleCountdown)) {
            square.sampleIndex = (square.sampleIndex + 1) & 7;
            forceUnsuppressed = true;
        }
        square.delay = 6 - apu.lfDiv;
    } else {
        unsigned extraDelay = 0;
        if (!square.justReloaded && phantomStep(square.sampleCountdown - 1)) {
            square.sampleIndex = (square.sampleIndex + 1) & 7;
            square.sampleSuppressed = false;
        } else if (isCgb() && square.sampleLength == 0x7FF && oldLength != 0x7FF && square.sampleSuppressed) {
            extraDelay = 2;  // Todo: verify with the schematics what's going on in here
        }
        // Timing quirk: if already active, sound starts 2 (2MHz) ticks earlier.
        square.delay = 4 - apu.lfDiv + extraDelay;
    }
    square.sampleCountdown = (square.sampleLength ^ 0x7FF) * 2 + square.delay;

    square.volume = envelope >> 4;
    /* The volume changes caused by NRx4 sound start takes effect instantly (i.e. the effect the previously
       started sound). The playback itself is not instant which is why we don't update the sample for other
       cases. */
    if (wasActive) updateSquareSample(channel, 0);
    square.volumeCountdown = envelope & 7;

    if ((envelope & 0xF8) != 0 && !wasActive) {
        apu.active[channel] = true;
        updateSample(channel, 0, 0);
        square.sampleSuppressed = !forceUnsuppressed;
    }
    if (square.pulseLength == 0) {
        square.pulseLength = 0x40;
        square.lengthEnabled = false;
    }
    if (channel == Square1) startSweep(wasActive);
}

void GameBoy::writeNr30(u8 value) {
    WaveChannel& wave = apu.wave;
    wave.enable = value & 0x80;
    if (wave.enable) return;

    wave.pulsed = false;
    if (apu.active[Wave]) {
        // Todo: I assume this happens on pre-CGB models; test this with an audible test
        if (wave.sampleCountdown == 0) {
            wave.sampleByte = ioRegisters[io::WAV_START + (reg.pc & 0xF)];
        } else if (wave.justRead && !isCgb()) {
            wave.sampleByte = ioRegisters[io::WAV_START + (io::NR30 & 0xF)];
        }
    }
    expire(Wave);
}

/// DMG bug: wave RAM gets corrupted if the channel is retriggerred 1 cycle before the APU reads from it.
void GameBoy::corruptWaveRam() {
    u8* const wave = &ioRegisters[io::WAV_START];
    const unsigned offset = ((apu.wave.sampleIndex + 1) >> 1) & 0xF;

    /* This glitch varies between models and even specific instances:
       DMG-B:     Both plain block copy and source-byte corruption have been observed.
       MGB, SGB2: Most instances behave non-deterministically, a few behave as emulated.

       The majority variant was measured on DMG and confirmed on MGB.
       Assume the remaining pre-CGB models share it; individual units may differ.

       Additionally, I believe DMGs, including those we behave differently than emulated,
       are all deterministic. */
    if (offset < 4) {
        wave[0] = wave[offset];
        return;
    }

    /* Retriggering also changes the first source byte, before copying the block.
       Physical RAM readbacks cover all eight input combinations and all three
       nonzero source blocks. Equal-time NOP and delayed DAC-off controls retain
       this behavior. The operands follow the existing read address/timing model;
       this does not claim an SRAM mechanism or apply to every instance. */
    u8* const block = &wave[offset & ~3];
    const u8 a = wave[0], b = block[0], c = wave[offset];
    block[0] = (a & b) | (a & c) | (b & c);
    std::copy_n(block, 4, wave);
}

void GameBoy::writeNr34(u8 value) {
    WaveChannel& wave = apu.wave;
    wave.sampleLength = (wave.sampleLength & 0xFF) | ((value & 7) << 8);
    if (value & 0x80) {
        wave.pulsed = true;
        const bool aboutToRead = apu.active[Wave] && wave.sampleCountdown == 0;
        if (!isCgb() && aboutToRead) corruptWaveRam();

        wave.sampleIndex = 0;
        if (aboutToRead) wave.sampleByte = ioRegisters[io::WAV_START];
        if (wave.enable) {
            apu.active[Wave] = true;
            updateSample(Wave, (wave.sampleByte >> 4) >> wave.shift, 0);
        }
        wave.sampleCountdown = (wave.sampleLength ^ 0x7FF) + 3;
        if (wave.pulseLength == 0) {
            wave.pulseLength = 0x100;
            wave.lengthEnabled = false;
        }
        // Note that we don't change the sample just yet! This was verified on hardware.
    }
    enableLength(Wave, value, wave.pulseLength, wave.lengthEnabled, 0x100);
}

void GameBoy::writeNr44(u8 value) {
    NoiseChannel& noise = apu.noise;
    if (value & 0x80) {
        noise.envelope.locked = false;
        noise.envelope.clock = false;
        if (!isCgb() && (noise.alignment & 3) != 0) {
            noise.delayedStart = 6;
        } else {
            noise.lfsr = 0;
            prepareNoiseStart();

            const u8 envelope = ioRegisters[io::NR42];
            noise.volume = envelope >> 4;
            noise.lfsrSample = false;
            noise.volumeCountdown = envelope & 7;
            noise.didStepCounter = (noise.alignment & 3) == 2;

            if (envelope & 0xF8) {
                apu.active[Noise] = true;
                updateSample(Noise, 0, 0);
            }
            if (noise.pulseLength == 0) {
                noise.pulseLength = 0x40;
                noise.lengthEnabled = false;
            }
        }
    }
    enableLength(Noise, value, noise.pulseLength, noise.lengthEnabled, 0x40);
}

}  // namespace gb
