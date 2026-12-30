// The audio unit over time. What writes to its registers do is in apu_registers.cpp.
#include "gameboy.hpp"

namespace gb {

namespace {

constexpr std::array<std::array<u8, 8>, 4> duties{{
    {0, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 0, 0, 1},
    {1, 0, 0, 0, 0, 1, 1, 1},
    {0, 1, 1, 1, 1, 1, 1, 0},
}};

constexpr double smooth(double x) { return 3 * x * x - 2 * x * x * x; }

}  // namespace

void EnvelopeClock::set(bool value, bool upwards, u8 volume) {
    if (clock == value) return;
    clock = value;
    if (value) shouldLock = upwards ? volume == 0xF : volume == 0;
    else locked |= shouldLock;
}

// Output.

/// NRx2 of the channels with an envelope.
u8 GameBoy::envelopeRegister(unsigned channel) const {
    return ioRegisters[channel == Square1 ? io::NR12 : channel == Square2 ? io::NR22 : io::NR42];
}

bool GameBoy::dacEnabled(unsigned channel) const {
    return channel == Wave ? apu.wave.enable : (envelopeRegister(channel) & 0xF8) != 0;
}

void GameBoy::updateSample(unsigned channel, u8 value, unsigned cyclesOffset) {
    if (value == 0 && apu.samples[channel] == 0) return;
    outputSample(channel, value, cyclesOffset);
}

void GameBoy::outputSample(unsigned channel, u8 value, unsigned cyclesOffset) {
    u8& current = apu.samples[channel];
    if (dacEnabled(channel)) current = value;
    if (!output.sampleRate) return;

    const u8 volumes = ioRegisters[io::NR50], channels = ioRegisters[io::NR51];
    const int right = channels & (1 << channel) ? (volumes & 7) + 1 : 0;
    const int left = channels & (0x10 << channel) ? ((volumes >> 4) & 7) + 1 : 0;
    const int amplitude = 0xF - current * 2;
    const Sample level{i16(amplitude * left), i16(amplitude * right)};
    if (output.maxCyclesPerSample == 1) [[unlikely]] {
        output.channels[channel].updateUnfiltered(level, cyclesOffset);
    } else {
        const u32 fraction = output.sampleFraction + output.fraction(cyclesOffset);
        output.channels[channel].update(level, ((fraction >> 8) * BandLimited::Phases) >> 20);
    }
}

void GameBoy::renderSample() {
    u8 enabledDacs = 0;
    int left = 0, right = 0;
    /* TODO: only measured on one DMG (CPU revision unconfirmed);
       DAC timing is assumed shared by all pre-CGB models. */
    const bool delayDac = !isCgb() && output.maxCyclesPerSample != 1;
    AudioOutput::Delayed& delayed = output.delayed[output.delayPosition];

    for (unsigned i = 0; i < Channels; i++) {
        double& discharge = output.discharge[i];
        double multiplier = AudioOutput::ChannelStep;
        if (dacEnabled(i)) {
            enabledDacs |= 1 << i;
            discharge += AudioOutput::AttackSpeed / output.sampleRate;
            if (discharge > 1) discharge = 1;
            else multiplier *= smooth(discharge);
        } else {
            discharge -= AudioOutput::DecaySpeed / output.sampleRate;
            if (discharge < 0) multiplier = discharge = 0;
            else multiplier *= smooth(discharge);
        }

        u32 gain = multiplier;
        if (delayDac) {
            /* DAC gain is applied after synthesis. Match the filter's midpoint
               delay so enabling a DAC cannot precede its digital waveform. */
            const u8 next = gain;
            gain = delayed.multiplier[i];
            delayed.multiplier[i] = next;
        }
        const Sample sample = output.channels[i].read(gain);
        left += sample.left;
        right += sample.right;
    }
    if (delayDac) {
        const u8 next = enabledDacs;
        enabledDacs = delayed.enabled;
        delayed.enabled = next;
        output.delayPosition = (output.delayPosition + 1) % output.delayed.size();
    }

    constexpr u32 whole = 1 << 28;
    output.cyclesSinceRender = 0;
    output.sampleFraction = output.sampleFraction < whole ? 0 : output.sampleFraction - whole;

    /* On pre-CGB models, the last DAC disconnects the mixer without waiting for discharge.
       Apply the same synthesis delay to connection and gain, then hold the
       coupling capacitor while disconnected.
       TODO: only measured on one DMG (CPU revision unconfirmed);
       assumed shared by all pre-CGB models. */
    Sample filtered;
    if (isCgb() || enabledDacs) {
        // A highpass filter similar to the one used on hardware
        const i16 mixedLeft = left, mixedRight = right;
        filtered = {i16(mixedLeft - i16(output.highpassLeft)), i16(mixedRight - i16(output.highpassRight))};
        output.highpassLeft = mixedLeft - (mixedLeft - output.highpassLeft) * output.highpassRate;
        output.highpassRight = mixedRight - (mixedRight - output.highpassRight) * output.highpassRate;
    }
    host.sample(filtered);
}

// Levels.

void GameBoy::updateSquareSample(unsigned channel, unsigned cycles) {
    const SquareChannel& square = apu.square[channel];
    if (square.sampleSuppressed) return;

    /* DUWO/DOME sample duty on the frequency clock, not envelope writes or
       retriggers. Volume still changes immediately against the retained bit.
       TODO: only measured on one DMG (CPU revision unconfirmed);
       assumed shared by all pre-CGB models. */
    const u8 duty = ioRegisters[channel == Square1 ? io::NR11 : io::NR21] >> 6;
    const bool high = isCgb() ? duties[duty][square.sampleIndex] : square.dutyOutput;
    updateSample(channel, high ? square.volume : 0, cycles);
}

void GameBoy::updateWaveSample(unsigned cycles) {
    const u8 level = apu.wave.sampleIndex & 1 ? apu.wave.sampleByte & 0xF : apu.wave.sampleByte >> 4;
    updateSample(Wave, level >> apu.wave.shift, cycles);
}

/// Ends the sound of a channel.
void GameBoy::expire(unsigned channel) {
    apu.active[channel] = false;
    updateSample(channel, 0, 0);
}

// Envelopes, lengths and the sweep, which DIV drives.

void GameBoy::tickEnvelope(unsigned channel) {
    EnvelopeClock& clock = channel == Noise ? apu.noise.envelope : apu.square[channel].envelope;
    if (!clock.clock) return;
    clock.stop();
    if (clock.locked) return;

    const u8 control = envelopeRegister(channel);
    if (!(control & 7)) return;

    u8& volume = channel == Noise ? apu.noise.volume : apu.square[channel].volume;
    volume += control & 8 ? 1 : -1;

    if (!apu.active[channel]) return;
    if (channel == Noise) updateSample(Noise, apu.noise.lfsr & 1 ? volume : 0, 0);
    else updateSquareSample(channel, 0);
}

void GameBoy::tickEnvelopes() {
    for (unsigned channel : {Square1, Square2, Noise}) tickEnvelope(channel);
}

void GameBoy::delayedEnvelopeTick() {
    apu.pendingEnvelopeTick = false;
    if (!apu.enabled) return;
    runApu(true);
    tickEnvelopes();
}

void GameBoy::tickLengths() {
    const auto tick = [this](unsigned channel, auto& state) {
        if (state.lengthEnabled && state.pulseLength && --state.pulseLength == 0) expire(channel);
    };
    tick(Square1, apu.square[0]);
    tick(Square2, apu.square[1]);
    tick(Wave, apu.wave);
    tick(Noise, apu.noise);
}

void GameBoy::apuDivEvent() {
    using enum Apu::SkipDivEvent;
    runApu(true);
    if (!apu.enabled) return;

    if (apu.skipDivEvent == Skip) {
        apu.skipDivEvent = Skipped;
        return;
    }
    if (apu.skipDivEvent == Skipped) apu.skipDivEvent = Inactive;
    else apu.divDivider++;

    if ((apu.divDivider & 7) == 7) {
        const auto count = [](auto& state) {
            if (!state.envelope.clock) state.volumeCountdown = (state.volumeCountdown - 1) & 7;
        };
        count(apu.square[0]);
        count(apu.square[1]);
        count(apu.noise);
    }

    if (doubleSpeed) apu.pendingEnvelopeTick = true;
    else tickEnvelopes();

    if ((apu.divDivider & 1) == 1) tickLengths();

    if ((apu.divDivider & 3) == 3) {
        apu.sweep.countdown = (apu.sweep.countdown + 1) & 7;
        triggerSweepCalculation();
    }
}

void GameBoy::apuDivSecondaryEvent() {
    runApu(true);
    if (!apu.enabled) return;

    const auto start = [this](unsigned channel, auto& state) {
        if (!apu.active[channel] || state.volumeCountdown != 0) return;
        const u8 control = envelopeRegister(channel);
        state.volumeCountdown = control & 7;
        state.envelope.set(state.volumeCountdown != 0, control & 8, state.volume);
    };
    start(Square1, apu.square[0]);
    start(Square2, apu.square[1]);
    start(Noise, apu.noise);
}

void GameBoy::sweepCalculationDone(unsigned cyclesOffset) {
    auto& sweep = apu.sweep;
    // APU bug: sweep frequency is checked after adding the sweep delta twice
    if (sweep.restartHold == 0) sweep.shadowLength = apu.square[0].sampleLength;
    const bool negate = ioRegisters[io::NR10] & 8;
    if (negate) sweep.addend ^= 0x7FF;
    if (sweep.shadowLength + sweep.addend > 0x7FF && !negate) {
        apu.active[Square1] = false;
        updateSample(Square1, 0, cyclesOffset);
    }
    sweep.completedAddend = sweep.addend;
}

void GameBoy::triggerSweepCalculation() {
    auto& sweep = apu.sweep;
    const u8 control = ioRegisters[io::NR10];
    if (!(control & 0x70) || sweep.countdown != 7) return;

    if (control & 0x07) {
        apu.square[0].sampleLength = (sweep.addend + sweep.shadowLength + (control & 0x8 ? 1 : 0)) & 0x7FF;
    }
    if (sweep.restartHold == 0) sweep.addend = apu.square[0].sampleLength >> (control & 7);

    // Recalculation and overflow check only occurs after a delay
    sweep.calculateCountdown = control & 0x7;
    // TODO: this is a hack because DIV write timing is inaccurate. Will probably break on odd mode.
    sweep.reloadTimer = !doubleSpeed && duringDivWrite ? 1 : 1 + apu.lfDiv;
    sweep.unshifted = !(control & 0x7);
    sweep.countdown = ((control >> 4) & 7) ^ 7;
    if (sweep.calculateCountdown == 0) sweep.instantCalculationDone = true;
}

// Time.

/// What an inactive wave channel would read.
u8 GameBoy::readWaveBus() const {
    /* Model the inactive DMG wave bus as pulled high. The held sample changes
       on a sample clock, not immediately on length expiry or retrigger.
       Preserve the existing pending-read behavior if its gate has stopped. */
    if (!isCgb() && !apu.active[Wave] && apu.wave.enable && apu.wave.pulsed) return 0xFF;
    return ioRegisters[io::WAV_START + (addressBus & 0xF)];
}

void GameBoy::runSweep(unsigned cycles) {
    auto& sweep = apu.sweep;
    unsigned ticks = cycles / 2;
    if ((cycles & 1) && !apu.lfDiv) ticks++;

    if (sweep.reloadTimer > ticks) {
        sweep.reloadTimer -= ticks;
        ticks = 0;
    } else {
        if (sweep.reloadTimer && !sweep.calculateCountdown && sweep.instantCalculationDone) {
            sweepCalculationDone(-cycles);
        }
        sweep.instantCalculationDone = false;
        ticks -= sweep.reloadTimer;
        sweep.reloadTimer = 0;
    }

    // Calculation is paused if the lower bits are 0
    if (sweep.calculateCountdown && ((ioRegisters[io::NR10] & 7) || sweep.unshifted)) {
        if (sweep.calculateCountdown > ticks) {
            sweep.calculateCountdown -= ticks;
        } else {
            sweep.calculateCountdown = 0;
            sweepCalculationDone(-cycles);
        }
    }

    sweep.restartHold = sweep.restartHold > cycles ? sweep.restartHold - cycles : 0;
}

void GameBoy::runSquare(unsigned channel, unsigned cycles) {
    SquareChannel& square = apu.square[channel];
    /* On pre-CGB models, length/sweep expiry gates output, not the frequency
       clock. GEXU/BUTA keep the duty sequencer running until DAC off.
       TODO: only measured on one DMG (CPU revision unconfirmed);
       assumed shared by all pre-CGB models. */
    if (!apu.active[channel] && (isCgb() || !square.clockActive)) return;

    unsigned left = cycles;
    square.delay = square.delay < left ? 0 : square.delay - left;
    while (left > square.sampleCountdown) {
        left -= square.sampleCountdown + 1;
        square.reload();
        square.sampleIndex = (square.sampleIndex + 1) & 7;
        const u8 duty = ioRegisters[channel == Square1 ? io::NR11 : io::NR21] >> 6;
        square.dutyOutput = duties[duty][square.sampleIndex];
        square.sampleSuppressed = false;
        square.didTick = true;
        if (apu.active[channel]) updateSquareSample(channel, cycles - left);
    }
    square.justReloaded = left == 0;
    square.sampleCountdown -= left;
}

void GameBoy::runWave(unsigned cycles) {
    WaveChannel& wave = apu.wave;
    unsigned left = cycles;
    wave.justRead = false;
    if (apu.active[Wave]) {
        while (left > wave.sampleCountdown) {
            left -= wave.sampleCountdown + 1;
            wave.sampleCountdown = wave.sampleLength ^ 0x7FF;
            wave.sampleIndex = (wave.sampleIndex + 1) & 0x1F;
            wave.sampleByte = ioRegisters[io::WAV_START + (wave.sampleIndex >> 1)];
            updateWaveSample(cycles - left);
            wave.justRead = true;
        }
        if (left) {
            wave.sampleCountdown -= left;
            wave.justRead = false;
        }
    } else if (wave.enable && wave.pulsed) {
        while (left > wave.sampleCountdown) {
            left -= wave.sampleCountdown + 1;
            wave.sampleCountdown = wave.sampleLength ^ 0x7FF;
            if (left) wave.sampleByte = readWaveBus();
            else wave.buggedReadCountdown = 1;
        }
        wave.sampleCountdown -= left;
        if (wave.sampleCountdown == 0) wave.buggedReadCountdown = 2;
    }
}

void GameBoy::runNoise(unsigned cycles) {
    NoiseChannel& noise = apu.noise;
    // TODO: verify these conditions one a DMG somehow
    if (!noise.counterActive && !noise.backgroundCounterActive) return;

    const u8 control = ioRegisters[io::NR43];
    const u8 divisor = control & 7 ? (control & 7) << 2 : 2;
    const u16 mask = 1 << (control >> 4);
    unsigned left = cycles;
    if (noise.counterCountdown == 0) noise.counterCountdown = divisor;
    while (left >= noise.counterCountdown) {
        left -= noise.counterCountdown;
        noise.counterCountdown = divisor;
        const bool oldBit = noise.counter & mask;
        noise.tickCounter();
        noise.didStepCounter = true;
        const bool newBit = noise.counter & mask;
        if (!apu.active[Noise]) continue;

        /* DMG's JOTO feedback latch clocks on the falling edge; the
           shift stages clock on the rising edge. Reset clears both, so
           a rising edge before the first falling edge shifts in zero. */
        if (!isCgb() && oldBit && !newBit) noise.feedbackLatch = noise.feedback();
        if (newBit && !oldBit) clockLfsr(cycles - left);
    }
    noise.counterCountdown -= left;
    noise.countdownReloaded = left == 0;
}

/// Whether what the channels do in that time can't wait any longer.
bool GameBoy::apuIsDue(unsigned cycles) const {
    return cycles + output.cyclesSinceRender >= output.maxCyclesPerSample || output.sampleCycles >= CpuFrequency ||
           apu.sweep.calculateCountdown || apu.sweep.restartHold || apu.sweep.reloadTimer ||
           apu.wave.buggedReadCountdown || (apu.wave.enable && apu.wave.pulsed);
}

bool GameBoy::renderIfDue() {
    if (output.sampleCycles < CpuFrequency) return false;
    output.sampleCycles -= CpuFrequency;
    renderSample();
    return true;
}

void GameBoy::runApu(bool force) {
    unsigned cycles = apu.cycles;
    if (!force && !apuIsDue(cycles)) return;

    // Force renders to never be more than maxCyclesPerSample apart by spliting runs.
    while (cycles + output.cyclesSinceRender > output.maxCyclesPerSample) {
        /* We're already past maxCyclesPerSample. This can happen when changing clock rates, etc.
           Let this sample render normally. */
        if (output.cyclesSinceRender > output.maxCyclesPerSample) [[unlikely]] break;

        // Run for just enough cycles to reach maxCyclesPerSample
        apu.cycles = output.maxCyclesPerSample - output.cyclesSinceRender;
        if (apu.cycles == 0) {
            renderIfDue();
            break;
        }
        cycles -= apu.cycles;
        runApu(true);
        if (!force) {
            apu.cycles = cycles;
            if (!apuIsDue(cycles)) return;
        }
    }

    apu.cycles = 0;
    if (cycles) {
        runChannels(cycles);
    } else {
        // This can happen in pre-CGB stop mode
        while (renderIfDue()) {}
    }
}

void GameBoy::runChannels(unsigned cycles) {
    WaveChannel& wave = apu.wave;
    if (wave.buggedReadCountdown > cycles) [[unlikely]] {
        wave.buggedReadCountdown -= cycles;
    } else if (wave.buggedReadCountdown) [[unlikely]] {
        wave.buggedReadCountdown = 0;
        wave.sampleByte = readWaveBus();
        if (apu.active[Wave]) updateWaveSample(0);
    }

    bool startNoise = false;
    if (!stopped || isCgb()) [[likely]] {
        if (apu.noise.delayedStart > cycles) {
            apu.noise.delayedStart -= cycles;
        } else if (apu.noise.delayedStart == cycles) {
            apu.noise.delayedStart = 0;
            startNoise = true;
        } else if (apu.noise.delayedStart) {
            // Split it into two
            cycles -= apu.noise.delayedStart;
            apu.cycles = apu.noise.delayedStart;
            runApu(true);
        }
        // To align the square signal to 1MHz
        apu.lfDiv ^= cycles & 1;
        apu.noise.alignment += cycles;

        runSweep(cycles);
        runSquare(Square1, cycles);
        runSquare(Square2, cycles);
        runWave(cycles);
        runNoise(cycles);
    }

    if (output.sampleRate) {
        output.cyclesSinceRender += cycles;
        output.sampleFraction += output.fraction(cycles);
        renderIfDue();
    }
    if (startNoise) writeApu(io::NR44, ioRegisters[io::NR44] | 0x80);
}

}  // namespace gb
