// The state of the audio unit, and the synthesis of what comes out of it.
#pragma once

#include <array>
#include <cstddef>

#include "host.hpp"
#include "types.hpp"

namespace gb {

enum Channel : unsigned { Square1, Square2, Wave, Noise, Channels };

struct EnvelopeClock {
    bool locked = false;      // Represents FYNO's output on channel 4
    bool clock = false;       // Represents FOSY on channel 4
    bool shouldLock = false;  // Represents FYNO's input on channel 4

    void set(bool value, bool upwards, u8 volume);
    void stop() { set(false, false, 0); }
};

struct SquareChannel {
    u16 pulseLength = 0;  // Reloaded from NRX1 (xorred), in 256Hz DIV ticks
    u8 volume = 0;           // Reloaded from NRX2
    u8 volumeCountdown = 0;  // Reloaded from NRX2
    u8 sampleIndex = 0;
    bool sampleSuppressed = false;

    u16 sampleCountdown = 0;  // In APU ticks (reloaded from sampleLength, xorred $7FF)
    u16 sampleLength = 0;     // From NRX3, NRX4, in APU ticks
    bool lengthEnabled = false;  // NRX4
    EnvelopeClock envelope;
    u8 delay = 0;  // Hack for CGB D/E phantom step due to how sampleCountdown is implemented
    bool didTick = false;
    bool justReloaded = false;

    /// DMG pulse frequency gates survive length/sweep expiry until DAC or APU off.
    bool clockActive = false;
    /// DMG DUWO/DOME hold the duty bit independently of the envelope volume.
    bool dutyOutput = false;

    void reload() { sampleCountdown = (sampleLength ^ 0x7FF) * 2 + 1; }
};

struct WaveChannel {
    bool enable = false;  // NR30
    u16 pulseLength = 0;  // Reloaded from NR31 (xorred), in 256Hz DIV ticks
    u8 shift = 0;            // NR32
    u16 sampleLength = 0;    // NR33, NR34, in APU ticks
    bool lengthEnabled = false;  // NR34

    u16 sampleCountdown = 0;  // In APU ticks (reloaded from sampleLength, xorred $7FF)
    u8 sampleIndex = 0;
    u8 sampleByte = 0;
    bool justRead = false;
    bool pulsed = false;
    u8 buggedReadCountdown = 0;
};

struct NoiseChannel {
    u16 pulseLength = 0;  // Reloaded from NR41 (xorred), in 256Hz DIV ticks
    u8 volume = 0;           // Reloaded from NR42
    u8 volumeCountdown = 0;  // Reloaded from NR42
    u16 lfsr = 0;
    bool narrow = false;

    u8 counterCountdown = 0;  // Counts from 0-7 to 0 to tick the counter (scaled from 512KHz to 2MHz)
    u16 counter = 0;          // A bit from this 14-bit register ticks the LFSR
    bool lengthEnabled = false;  // NR44

    u8 alignment = 0;  // If (NR43 & 7) != 0, samples are aligned to 512KHz clock instead of
                       // 1MHz. This variable keeps track of the alignment.
    bool lfsrSample = false;
    bool didStepCounter = false;
    bool countdownReloaded = false;
    u8 delayedStart = 0;  // DMG
    EnvelopeClock envelope;

    bool counterActive = false;
    bool backgroundCounterActive = false;
    bool steppedInNarrow = false;
    bool bit7BeforeStep = false;         // Used by some corruptions?
    bool startedWithDacDisabled = false;  // TODO: Background counting behaves slightly different this way?
    bool feedbackLatch = false;           // DMG JOTO, clocked opposite the shift stages

    bool feedback() const { return (lfsr ^ (lfsr >> 1) ^ 1) & 1; }
    /// The bits that a step can set.
    u16 highBits() const { return narrow ? 0x4040 : 0x4000; }
    void tickCounter() { counter = (counter + 1) & 0x3FFF; }
};

/// APU ticks are 2MHz, triggered by an internal APU clock.
struct Apu {
    bool enabled = false;
    u16 cycles = 0;

    std::array<u8, Channels> samples{};
    std::array<bool, Channels> active{};

    u8 divDivider = 0;  // The DIV register ticks the APU at 512Hz, but is then divided
                        // once more to generate 128Hz and 64Hz clocks
    u8 lfDiv = 0;  // The APU runs in 2MHz, but channels 1, 2 and 4 run in 1MHz so we need to divide the signal.

    enum class SkipDivEvent : u8 { Inactive, Skipped, Skip };
    SkipDivEvent skipDivEvent = SkipDivEvent::Inactive;
    bool pendingEnvelopeTick = false;

    /// The sweep of channel 1.
    struct {
        u8 countdown = 0;             // In 128Hz
        u8 calculateCountdown = 0;    // In 1MHz
        u8 reloadTimer = 0;           // In 1MHz, for glitches related to reloading calculateCountdown
        u16 addend = 0;
        u16 shadowLength = 0;
        bool unshifted = false;
        bool instantCalculationDone = false;
        u8 restartHold = 0;
        u16 completedAddend = 0;
    } sweep;

    std::array<SquareChannel, 2> square{};
    WaveChannel wave;
    NoiseChannel noise;
};

/// One channel on its way to the output: steps between levels are band limited.
class BandLimited {
public:
    static constexpr unsigned Width = 64;
    static constexpr unsigned Phases = 256;

    void update(Sample level, unsigned phase);
    /// Without the filter, for very high sample rates.
    void updateUnfiltered(Sample level, unsigned delay);
    Sample read(u32 multiplier);

private:
    struct Level {
        i32 left = 0, right = 0;
    };
    static constexpr unsigned Mask = Width * 2 - 1;

    std::array<Level, Width * 2> steps{};
    Level sum;
    u8 position = 0;
    Sample input;
    Sample lastOutput;
    unsigned silence = 0;
};

struct AudioOutput {
    /// Divides nicely and never overflows with 4 channels and 8 (1-8) volume levels.
    static constexpr int ChannelStep = 0xFF0 / 0xF / 8;
    /// Of a DAC, 1 / length in seconds.
    static constexpr double AttackSpeed = 20000, DecaySpeed = 20000;
    static constexpr unsigned CachedMultiples = 64;

    unsigned sampleRate = 0;
    unsigned sampleCycles = 0;  // Counts by sampleRate until it reaches the clock frequency
    unsigned maxCyclesPerSample = 0x400;
    u32 cyclesSinceRender = 0;
    u32 sampleFraction = 0;  // Counter in 1 / sampleRate, in 4.28 fixed format
    std::array<u32, CachedMultiples> fractionMultiples{};

    std::array<BandLimited, Channels> channels{};
    std::array<double, Channels> discharge{};

    struct Delayed {
        std::array<u8, Channels> multiplier{};
        u8 enabled = 0;
    };
    std::array<Delayed, BandLimited::Width / 2> delayed{};
    std::size_t delayPosition = 0;

    double highpassRate = 0;
    double highpassLeft = 0, highpassRight = 0;

    void setSampleRate(unsigned rate);
    /// The part of a sample that so many cycles take.
    u32 fraction(unsigned cycles) const {
        if (cycles == 0) [[unlikely]] return 0;
        if (cycles <= CachedMultiples) [[likely]] return fractionMultiples[cycles - 1];
        return fractionMultiples[0] * cycles;
    }
};

}  // namespace gb
