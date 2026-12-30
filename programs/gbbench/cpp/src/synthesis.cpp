// Band limited synthesis loosely based on: http://www.slack.net/~ant/bl-synth/
#include <cmath>
#include <cstdlib>
#include <numbers>
#include <vector>

#include "apu.hpp"

namespace gb {

namespace {

constexpr int Width = BandLimited::Width;
constexpr int Phases = BandLimited::Phases;
constexpr i32 One = 0x10000;  // Fixed point

using Steps = std::array<std::array<i32, Width>, Phases>;

/// A step from 0 to 1 as differences between samples, at each part of a sample that it can start at.
Steps makeSteps() {
    constexpr int size = Width * Phases;
    std::vector<double> master(size);

    constexpr double lowpass = 15.0 / 16.0;  // 1.0 means using Nyquist as the exact cutoff
    constexpr double toAngle = std::numbers::pi / Phases * lowpass;
    double sum = 0;
    for (int i = 0; i < size; i++) {
        // Exact Blackman window
        constexpr double a0 = 7938 / 18608.0;
        constexpr double a1 = 9240 / 18608.0;
        constexpr double a2 = 1430 / 18608.0;
        const double windowAngle = (2.0 * std::numbers::pi * i) / size;
        const double window = a0 - a1 * std::cos(windowAngle) + a2 * std::cos(2 * windowAngle);

        const double angle = (i - size / 2) * toAngle;
        master[i] = (angle == 0 ? 1 : std::sin(angle) / angle) * window;
        sum += master[i];
    }
    for (double& each : master) each /= sum;

    Steps steps{};
    for (int phase = 0; phase < Phases; phase++) {
        i32 error = One;
        for (int i = 0; i < Width; i++) {
            double part = 0;
            for (int j = 0; j < Phases; j++) {
                const int index = i * Phases - phase + j;
                if (index >= 0) part += master[index];
            }
            steps[phase][i] = i32(part * One);
            error -= steps[phase][i];
        }
        // Make sure the deltas sum to 1.0
        steps[phase][Width / 2] += error;
    }
    return steps;
}

const Steps bandLimitedSteps = makeSteps();

}  // namespace

void BandLimited::update(Sample level, unsigned phase) {
    if (level == input) return;
    const int left = level.left - input.left;
    const int right = level.right - input.right;
    input = level;

    const auto& step = bandLimitedSteps[phase % Phases];
    const unsigned start = position + phase / Phases;
    for (unsigned i = 0; i < Width; i++) {
        Level& target = steps[(start + i) & Mask];
        target.left += left * step[i];
        target.right += right * step[i];
    }
}

void BandLimited::updateUnfiltered(Sample level, unsigned delay) {
    if (level == input) return;
    Level& target = steps[(position + delay) & Mask];
    target.left += (level.left - input.left) * One;
    target.right += (level.right - input.right) * One;
    input = level;
}

Sample BandLimited::read(u32 multiplier) {
    Level& step = steps[position];
    sum.left += step.left;
    sum.right += step.right;
    step = {};
    position = (position + 1) & Mask;

    // Unsigned, so that it rounds down.
    const Sample output{i16(u32(sum.left) * multiplier / One), i16(u32(sum.right) * multiplier / One)};

    /* This hueristic will mute the channel if it's only playing an amplitude of 1 or 2 units, usually
       caused by rounding errors when the channel is playing a single frequency above Nyquist. */
    if (std::abs(output.left - lastOutput.left) > 4 || std::abs(output.right - lastOutput.right) > 4) {
        silence = 0;
        lastOutput = output;
        return output;
    }
    if (silence == 4000) return lastOutput;
    silence++;
    return output;
}

void AudioOutput::setSampleRate(unsigned rate) {
    sampleRate = rate;
    highpassRate = std::pow(0.999958, CpuFrequency / double(rate));
    maxCyclesPerSample = std::ceil(CpuFrequency / 2.0 / rate);
    fractionMultiples[0] = std::round(rate * 2.0 / CpuFrequency * (1 << 28));
    for (unsigned i = 1; i < CachedMultiples; i++) fractionMultiples[i] = fractionMultiples[0] * (i + 1);
}

}  // namespace gb
