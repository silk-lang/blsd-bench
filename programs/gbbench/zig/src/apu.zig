//! apu.c: the four sound channels, frame sequencer events, register
//! reads/writes and band-limited sample rendering.
const std = @import("std");
const gbm = @import("gb.zig");
const GB = gbm.GB;
const constants = @import("apu_constants.zig");

pub const BAND_LIMITED_WIDTH = 64;
pub const BAND_LIMITED_PHASES = 256;
pub const QUICK_MULTIPLY_COUNT = 64;
const BAND_LIMITED_ONE: u32 = 0x10000;
const BAND_LIMITED_BUFFER = BAND_LIMITED_WIDTH * 2;

const DAC_DECAY_SPEED = 20000;
const DAC_ATTACK_SPEED = 20000;
const MAX_CH_AMP = 0xFF0;
const CH_STEP = MAX_CH_AMP / 0xF / 8;

pub const SQUARE_1 = 0;
pub const SQUARE_2 = 1;
pub const WAVE = 2;
pub const NOISE = 3;
pub const N_CHANNELS = 4;

pub const HIGHPASS_OFF = 0;
pub const HIGHPASS_ACCURATE = 1;
pub const HIGHPASS_REMOVE_DC_OFFSET = 2;

const SKIP_DIV_EVENT_INACTIVE = 0;
const SKIP_DIV_EVENT_SKIPPED = 1;
const SKIP_DIV_EVENT_SKIP = 2;

/// GB_sample_t (the internal union also has a `packed` view; comparing both
/// halves is equivalent).
pub const Sample = struct {
    left: i16 = 0,
    right: i16 = 0,

    inline fn eql(x: Sample, y: Sample) bool {
        return x.left == y.left and x.right == y.right;
    }
};

const DoubleSample = struct {
    left: f64 = 0,
    right: f64 = 0,
};

pub const EnvelopeClock = struct {
    locked: bool = false,
    clock: bool = false,
    should_lock: bool = false,
};

const SquareChannel = struct {
    pulse_length: u16 = 0,
    current_volume: u8 = 0,
    volume_countdown: u8 = 0,
    current_sample_index: u8 = 0,
    sample_surpressed: bool = false,
    sample_countdown: u16 = 0,
    sample_length: u16 = 0,
    length_enabled: bool = false,
    envelope_clock: EnvelopeClock = .{},
    delay: u8 = 0,
    did_tick: bool = false,
    just_reloaded: bool = false,
};

const WaveChannel = struct {
    enable: bool = false,
    pulse_length: u16 = 0,
    shift: u8 = 0,
    sample_length: u16 = 0,
    length_enabled: bool = false,
    sample_countdown: u16 = 0,
    current_sample_index: u8 = 0,
    current_sample_byte: u8 = 0,
    wave_form_just_read: bool = false,
    pulsed: bool = false,
    bugged_read_countdown: u8 = 0,
};

const NoiseChannel = struct {
    pulse_length: u16 = 0,
    current_volume: u8 = 0,
    volume_countdown: u8 = 0,
    lfsr: u16 = 0,
    narrow: bool = false,
    counter_countdown: u8 = 0,
    counter: u16 = 0,
    length_enabled: bool = false,
    alignment: u8 = 0,
    current_lfsr_sample: bool = false,
    did_step_counter: bool = false,
    countdown_reloaded: bool = false,
    dmg_delayed_start: u8 = 0,
    envelope_clock: EnvelopeClock = .{},
};

/// GB_apu_t. All defaults are zero so `.{}` is the C memset.
pub const Apu = struct {
    global_enable: bool = false,
    apu_cycles: u16 = 0,
    samples: [N_CHANNELS]u8 = @splat(0),
    is_active: [N_CHANNELS]bool = @splat(false),
    div_divider: u8 = 0,
    lf_div: u8 = 0,
    square_sweep_countdown: u8 = 0,
    square_sweep_calculate_countdown: u8 = 0,
    square_sweep_calculate_countdown_reload_timer: u8 = 0,
    sweep_length_addend: u16 = 0,
    shadow_sweep_sample_length: u16 = 0,
    unshifted_sweep: bool = false,
    square_sweep_instant_calculation_done: bool = false,
    channel_1_restart_hold: u8 = 0,
    channel1_completed_addend: u16 = 0,
    square_channels: [2]SquareChannel = @splat(.{}),
    wave_channel: WaveChannel = .{},
    noise_channel: NoiseChannel = .{},
    skip_div_event: u8 = 0,
    pcm_mask: [2]u8 = @splat(0),
    apu_cycles_in_2mhz: bool = false,
    pending_envelope_tick: bool = false,
    noise_counter_active: bool = false,
    noise_background_counter_active: bool = false,
    lfsr_stepped_in_narrow: bool = false,
    lfsr_bit_7_before_step: bool = false,
    noise_started_with_dac_disabled: bool = false,
    noise_feedback_latch: bool = false,
    square_clock_active: [2]bool = @splat(false),
    square_duty_output: [2]bool = @splat(false),
};

const BandLimitedEntry = struct {
    left: i32 = 0,
    right: i32 = 0,
};

const BandLimited = struct {
    buffer: [BAND_LIMITED_BUFFER]BandLimitedEntry = @splat(.{}),
    output: BandLimitedEntry = .{},
    pos: u8 = 0,
    input: Sample = .{},
    last_output: Sample = .{},
    silence_detection: u32 = 0,
};

const DacDelay = struct {
    multiplier: [N_CHANNELS]u8 = @splat(0),
    enabled: u8 = 0,
};

/// GB_apu_output_t (recording/VGM/interference fields are out of scope).
pub const ApuOutput = struct {
    sample_rate: u32 = 0,
    sample_cycles: u32 = 0,
    max_cycles_per_sample: u32 = 0,
    cycles_since_render: u32 = 0,
    sample_fraction: u32 = 0,
    quick_fraction_multiply_cache: [QUICK_MULTIPLY_COUNT]u32 = @splat(0),
    band_limited: [N_CHANNELS]BandLimited = @splat(.{}),
    dac_discharge: [N_CHANNELS]f64 = @splat(0),
    dac_delay: [BAND_LIMITED_WIDTH / 2]DacDelay = @splat(.{}),
    dac_delay_pos: u8 = 0,
    channel_muted: [N_CHANNELS]bool = @splat(false),
    edge_triggered: [N_CHANNELS]bool = @splat(false),
    highpass_mode: u8 = HIGHPASS_OFF,
    highpass_rate: f64 = 0,
    highpass_diff: DoubleSample = .{},
    sample_callback: ?gbm.SampleCallback = null,
    square_sweep_disable_stepping: bool = false,
};

// ---------------------------------------------------------------------------
// Band limited synthesis

fn bandLimitedUpdate(bl: *BandLimited, input: Sample, phase_in: u32) void {
    if (input.eql(bl.input)) return;
    const delay: u32 = phase_in / BAND_LIMITED_PHASES;
    const phase: u32 = phase_in & (BAND_LIMITED_PHASES - 1);

    const delta_left: i32 = @as(i32, input.left) - @as(i32, bl.input.left);
    const delta_right: i32 = @as(i32, input.right) - @as(i32, bl.input.right);
    bl.input = input;

    const steps = &constants.band_limited_steps[phase];
    var i: u32 = 0;
    while (i < BAND_LIMITED_WIDTH) : (i += 1) {
        const offset = (i +% bl.pos +% delay) & (BAND_LIMITED_BUFFER - 1);
        bl.buffer[offset].left +%= delta_left *% steps[i];
        bl.buffer[offset].right +%= delta_right *% steps[i];
    }
}

fn bandLimitedUpdateUnfiltered(bl: *BandLimited, input: Sample, delay: u32) void {
    if (input.eql(bl.input)) return;
    const delta_left: i32 = @as(i32, input.left) - @as(i32, bl.input.left);
    const delta_right: i32 = @as(i32, input.right) - @as(i32, bl.input.right);
    bl.input = input;

    const offset = (bl.pos +% delay) & (BAND_LIMITED_BUFFER - 1);
    bl.buffer[offset].left +%= delta_left *% @as(i32, BAND_LIMITED_ONE);
    bl.buffer[offset].right +%= delta_right *% @as(i32, BAND_LIMITED_ONE);
}

/// C: int32 * uint32 is evaluated in unsigned arithmetic, divided as
/// unsigned, then truncated to int16.
inline fn scaleOutput(value: i32, multiplier: u32) i16 {
    const product: u32 = @as(u32, @bitCast(value)) *% multiplier;
    return @bitCast(@as(u16, @truncate(product / BAND_LIMITED_ONE)));
}

fn absDiff(x: i16, y: i16) u32 {
    const d: i32 = @as(i32, x) - @as(i32, y);
    return @intCast(if (d < 0) -d else d);
}

fn bandLimitedRead(bl: *BandLimited, multiplier: u32) Sample {
    bl.output.left +%= bl.buffer[bl.pos].left;
    bl.output.right +%= bl.buffer[bl.pos].right;

    bl.buffer[bl.pos].left = 0;
    bl.buffer[bl.pos].right = 0;
    bl.pos = (bl.pos +% 1) & (BAND_LIMITED_BUFFER - 1);

    var output: Sample = .{
        .left = scaleOutput(bl.output.left, multiplier),
        .right = scaleOutput(bl.output.right, multiplier),
    };

    if (absDiff(output.left, bl.last_output.left) > 4) {
        bl.silence_detection = 0;
        bl.last_output = output;
        return output;
    }
    if (absDiff(output.right, bl.last_output.right) > 4) {
        bl.silence_detection = 0;
        bl.last_output = output;
        return output;
    }

    if (bl.silence_detection == 4000) {
        output = bl.last_output;
    } else {
        bl.silence_detection += 1;
    }
    return output;
}

inline fn sampleFractionMultiply(gb: *GB, multiplier: u32) u32 {
    if (multiplier == 0) return 0;
    if (multiplier < QUICK_MULTIPLY_COUNT + 1) {
        return gb.apu_output.quick_fraction_multiply_cache[multiplier - 1];
    }
    return gb.apu_output.quick_fraction_multiply_cache[0] *% multiplier;
}

const duties = [32]u8{
    0, 0, 0, 0, 0, 0, 0, 1,
    1, 0, 0, 0, 0, 0, 0, 1,
    1, 0, 0, 0, 0, 1, 1, 1,
    0, 1, 1, 1, 1, 1, 1, 0,
};

pub fn isDacEnabled(gb: *GB, index: usize) bool {
    return switch (index) {
        SQUARE_1 => (gb.io_registers[gbm.IO_NR12] & 0xF8) != 0,
        SQUARE_2 => (gb.io_registers[gbm.IO_NR22] & 0xF8) != 0,
        WAVE => gb.apu.wave_channel.enable,
        NOISE => (gb.io_registers[gbm.IO_NR42] & 0xF8) != 0,
        else => unreachable,
    };
}

fn updateSampleInternal(gb: *GB, index: usize, value_in: i8, cycles_offset: u32, force_update: bool) void {
    var value = value_in;
    if (!force_update and value == 0 and gb.apu.samples[index] == 0) return;

    if (!isDacEnabled(gb, index)) {
        value = @bitCast(gb.apu.samples[index]);
    } else {
        gb.apu.samples[index] = @bitCast(value);
    }

    if (gb.apu_output.sample_rate != 0) {
        var right_volume: i32 = 0;
        if ((gb.io_registers[gbm.IO_NR51] & (@as(u8, 1) << @intCast(index))) != 0) {
            right_volume = (gb.io_registers[gbm.IO_NR50] & 7) + 1;
        }
        var left_volume: i32 = 0;
        if ((gb.io_registers[gbm.IO_NR51] & (@as(u8, 0x10) << @intCast(index))) != 0) {
            left_volume = ((gb.io_registers[gbm.IO_NR50] >> 4) & 7) + 1;
        }
        var output: Sample = .{};
        if (!gb.apu_output.channel_muted[index]) {
            const level: i32 = 0xF - @as(i32, value) * 2;
            output = .{
                .left = @truncate(level * left_volume),
                .right = @truncate(level * right_volume),
            };
        }
        if (gb.apu_output.max_cycles_per_sample == 1) {
            bandLimitedUpdateUnfiltered(&gb.apu_output.band_limited[index], output, cycles_offset);
        } else {
            const fraction = gb.apu_output.sample_fraction +% sampleFractionMultiply(gb, cycles_offset);
            bandLimitedUpdate(&gb.apu_output.band_limited[index], output, ((fraction >> 8) *% BAND_LIMITED_PHASES) >> 20);
        }
    }
}

inline fn updateSample(gb: *GB, index: usize, value: u8, cycles_offset: u32) void {
    updateSampleInternal(gb, index, @bitCast(value), cycles_offset, false);
}

fn smooth(x: f64) f64 {
    return 3 * x * x - 2 * x * x * x;
}

fn render(gb: *GB) void {
    var output: Sample = .{};
    var enabled_dacs: u8 = 0;
    const delay_dac = !gb.isCgb() and gb.apu_output.max_cycles_per_sample != 1;
    const sample_rate: f64 = @floatFromInt(gb.apu_output.sample_rate);

    inline for (0..N_CHANNELS) |i| {
        var multiplier: f64 = CH_STEP;

        // gb->model <= GB_MODEL_CGB_E always holds for the supported models.
        if (!isDacEnabled(gb, i)) {
            gb.apu_output.dac_discharge[i] -= @as(f64, DAC_DECAY_SPEED) / sample_rate;
            if (gb.apu_output.dac_discharge[i] < 0) {
                multiplier = 0;
                gb.apu_output.dac_discharge[i] = 0;
            } else {
                multiplier *= smooth(gb.apu_output.dac_discharge[i]);
            }
        } else {
            gb.apu_output.dac_discharge[i] += @as(f64, DAC_ATTACK_SPEED) / sample_rate;
            if (gb.apu_output.dac_discharge[i] > 1) {
                gb.apu_output.dac_discharge[i] = 1;
            } else {
                multiplier *= smooth(gb.apu_output.dac_discharge[i]);
            }
        }

        enabled_dacs |= @as(u8, @intFromBool(isDacEnabled(gb, i))) << i;

        if (delay_dac) {
            const slot = &gb.apu_output.dac_delay[gb.apu_output.dac_delay_pos];
            const delayed: u8 = slot.multiplier[i];
            slot.multiplier[i] = @intFromFloat(multiplier);
            multiplier = @floatFromInt(delayed);
        }
        const channel_output = bandLimitedRead(&gb.apu_output.band_limited[i], @intFromFloat(multiplier));

        output.left = @truncate(@as(i32, output.left) + channel_output.left);
        output.right = @truncate(@as(i32, output.right) + channel_output.right);
    }
    if (delay_dac) {
        const slot = &gb.apu_output.dac_delay[gb.apu_output.dac_delay_pos];
        const delayed = slot.enabled;
        slot.enabled = enabled_dacs;
        enabled_dacs = delayed;
        gb.apu_output.dac_delay_pos = (gb.apu_output.dac_delay_pos + 1) % (BAND_LIMITED_WIDTH / 2);
    }
    gb.apu_output.cycles_since_render = 0;
    if (gb.apu_output.sample_fraction < (1 << 28)) {
        gb.apu_output.sample_fraction = 0;
    } else {
        gb.apu_output.sample_fraction -= 1 << 28;
    }

    var filtered_output: Sample = .{};
    if (gb.isCgb() or enabled_dacs != 0) {
        const out = &gb.apu_output;
        if (out.highpass_mode != HIGHPASS_OFF) {
            const dl: i16 = @intFromFloat(out.highpass_diff.left);
            const dr: i16 = @intFromFloat(out.highpass_diff.right);
            filtered_output = .{
                .left = @truncate(@as(i32, output.left) - dl),
                .right = @truncate(@as(i32, output.right) - dr),
            };
        } else {
            filtered_output = output;
        }

        switch (out.highpass_mode) {
            HIGHPASS_OFF => out.highpass_diff = .{ .left = 0, .right = 0 },
            HIGHPASS_ACCURATE => {
                const ol: f64 = @floatFromInt(output.left);
                const orr: f64 = @floatFromInt(output.right);
                out.highpass_diff = .{
                    .left = ol - (ol - out.highpass_diff.left) * out.highpass_rate,
                    .right = orr - (orr - out.highpass_diff.right) * out.highpass_rate,
                };
            },
            HIGHPASS_REMOVE_DC_OFFSET => {
                var mask: u32 = gb.io_registers[gbm.IO_NR51];
                var left_volume: u32 = 0;
                var right_volume: u32 = 0;
                var i: u32 = N_CHANNELS;
                while (i > 0) {
                    i -= 1;
                    if ((enabled_dacs & (@as(u8, 1) << @intCast(i))) != 0) {
                        if ((mask & 1) != 0) {
                            left_volume += ((gb.io_registers[gbm.IO_NR50] & 7) + 1) * @as(u32, CH_STEP) * 0xF;
                        }
                        if ((mask & 0x10) != 0) {
                            right_volume += (((gb.io_registers[gbm.IO_NR50] >> 4) & 7) + 1) * @as(u32, CH_STEP) * 0xF;
                        }
                    }
                    mask >>= 1;
                }
                const lv: f64 = @floatFromInt(left_volume);
                const rv: f64 = @floatFromInt(right_volume);
                out.highpass_diff = .{
                    .left = lv * (1 - out.highpass_rate) + out.highpass_diff.left * out.highpass_rate,
                    .right = rv * (1 - out.highpass_rate) + out.highpass_diff.right * out.highpass_rate,
                };
            },
            else => {},
        }
    }

    // interference_volume is always 0 in this port (GB_set_interference_volume
    // is never called), so the interference block is not reachable.
    gb.apu_output.sample_callback.?(gb, &filtered_output);
}

fn updateSquareSample(gb: *GB, index: usize, cycles: u32) void {
    const ch = &gb.apu.square_channels[index];
    if (ch.sample_surpressed) {
        return;
    }
    const duty: u8 = gb.io_registers[if (index == SQUARE_1) gbm.IO_NR11 else gbm.IO_NR21] >> 6;
    const output: bool = if (!gb.isCgb())
        gb.apu.square_duty_output[index]
    else
        duties[ch.current_sample_index + duty * 8] != 0;
    updateSample(gb, index, if (output) ch.current_volume else 0, cycles);
}

inline fn updateWaveSample(gb: *GB, cycles: u32) void {
    const w = &gb.apu.wave_channel;
    const shift: u3 = @intCast(w.shift);
    if ((w.current_sample_index & 1) != 0) {
        updateSample(gb, WAVE, (w.current_sample_byte & 0xF) >> shift, cycles);
    } else {
        updateSample(gb, WAVE, (w.current_sample_byte >> 4) >> shift, cycles);
    }
}

inline fn setEnvelopeClock(clock: *EnvelopeClock, value: bool, direction: bool, volume: u8) void {
    if (clock.clock == value) return;
    if (value) {
        clock.clock = true;
        clock.should_lock = (volume == 0xF and direction) or (volume == 0x0 and !direction);
    } else {
        clock.clock = false;
        clock.locked = clock.locked or clock.should_lock;
    }
}

fn nrx2GlitchInner(volume: *u8, value: u8, old_value: u8, countdown: *u8, lock: *EnvelopeClock) void {
    if (lock.clock) {
        countdown.* = value & 7;
    }
    var should_tick = (value & 7) != 0 and (old_value & 7) == 0 and !lock.locked;
    const should_invert = ((value & 8) ^ (old_value & 8)) != 0;

    if ((value & 0xF) == 8 and (old_value & 0xF) == 8 and !lock.locked) {
        should_tick = true;
    }

    if (should_invert) {
        if ((value & 8) != 0) {
            if ((old_value & 7) == 0 and !lock.locked) {
                volume.* ^= 0xF;
            } else {
                volume.* = 0xE -% volume.*;
                volume.* &= 0xF;
            }
            should_tick = false;
        } else {
            volume.* = 0x10 -% volume.*;
            volume.* &= 0xF;
        }
    }
    if (should_tick) {
        if ((value & 8) != 0) {
            volume.* +%= 1;
        } else {
            volume.* -%= 1;
        }
        volume.* &= 0xF;
    } else if ((value & 7) == 0 and lock.clock) {
        setEnvelopeClock(lock, false, false, 0);
    }
}

fn nrx2Glitch(gb: *GB, volume: *u8, value: u8, old_value: u8, countdown: *u8, lock: *EnvelopeClock) void {
    if (gb.model <= gbm.MODEL_CGB_C) {
        nrx2GlitchInner(volume, 0xFF, old_value, countdown, lock);
        nrx2GlitchInner(volume, value, 0xFF, countdown, lock);
    } else {
        nrx2GlitchInner(volume, value, old_value, countdown, lock);
    }
}

fn tickSquareEnvelope(gb: *GB, index: usize) void {
    const ch = &gb.apu.square_channels[index];
    setEnvelopeClock(&ch.envelope_clock, false, false, 0);
    if (ch.envelope_clock.locked) return;
    const nrx2 = gb.io_registers[if (index == SQUARE_1) gbm.IO_NR12 else gbm.IO_NR22];

    if ((nrx2 & 7) == 0) return;
    if (gb.cgb_double_speed) {
        if (index == SQUARE_1) {
            gb.apu.pcm_mask[0] &= gb.apu.square_channels[SQUARE_1].current_volume | 0xF1;
        } else {
            // GB_MODEL_CGB_0 special case is not reachable with the supported models.
            const mask: u8 = 0x3F;
            gb.apu.pcm_mask[0] &= @truncate((@as(u32, gb.apu.square_channels[SQUARE_2].current_volume) << 4) | mask);
        }
    }

    setEnvelopeClock(&ch.envelope_clock, false, false, 0);

    if ((nrx2 & 8) != 0) {
        ch.current_volume +%= 1;
    } else {
        ch.current_volume -%= 1;
    }

    if (gb.apu.is_active[index]) {
        updateSquareSample(gb, index, 0);
    }
}

fn tickNoiseEnvelope(gb: *GB) void {
    const ch = &gb.apu.noise_channel;
    setEnvelopeClock(&ch.envelope_clock, false, false, 0);
    if (ch.envelope_clock.locked) return;

    const nr42 = gb.io_registers[gbm.IO_NR42];
    if ((nr42 & 7) == 0) return;

    if (gb.cgb_double_speed) {
        gb.apu.pcm_mask[1] &= @truncate((@as(u32, ch.current_volume) << 4) | 0x1F);
    }

    if ((nr42 & 8) != 0) {
        ch.current_volume +%= 1;
    } else {
        ch.current_volume -%= 1;
    }

    if (gb.apu.is_active[NOISE]) {
        updateSample(gb, NOISE, if ((ch.lfsr & 1) != 0) ch.current_volume else 0, 0);
    }
}

fn sweepCalculationDone(gb: *GB, cycles: u32) void {
    // APU bug: sweep frequency is checked after adding the sweep delta twice
    if (gb.apu.channel_1_restart_hold == 0) {
        gb.apu.shadow_sweep_sample_length = gb.apu.square_channels[SQUARE_1].sample_length;
    }
    if ((gb.io_registers[gbm.IO_NR10] & 8) != 0) {
        gb.apu.sweep_length_addend ^= 0x7FF;
    }
    if (@as(u32, gb.apu.shadow_sweep_sample_length) + gb.apu.sweep_length_addend > 0x7FF and (gb.io_registers[gbm.IO_NR10] & 8) == 0) {
        gb.apu.is_active[SQUARE_1] = false;
        updateSample(gb, SQUARE_1, 0, @as(u32, gb.apu.square_sweep_calculate_countdown) * 2 -% cycles);
    }
    gb.apu.channel1_completed_addend = gb.apu.sweep_length_addend;
}

fn triggerSweepCalculation(gb: *GB) void {
    const nr10 = gb.io_registers[gbm.IO_NR10];
    if ((nr10 & 0x70) != 0 and gb.apu.square_sweep_countdown == 7) {
        if ((nr10 & 0x07) != 0) {
            gb.apu.square_channels[SQUARE_1].sample_length =
                gb.apu.sweep_length_addend +% gb.apu.shadow_sweep_sample_length +% @as(u16, @intFromBool((nr10 & 0x8) != 0));
            gb.apu.square_channels[SQUARE_1].sample_length &= 0x7FF;
        }
        if (gb.apu.channel_1_restart_hold == 0) {
            gb.apu.sweep_length_addend = gb.apu.square_channels[SQUARE_1].sample_length;
            gb.apu.sweep_length_addend >>= @intCast(nr10 & 7);
        }

        // Recalculation and overflow check only occurs after a delay
        gb.apu.square_sweep_calculate_countdown = nr10 & 0x7;
        gb.apu.square_sweep_calculate_countdown_reload_timer = 1 + gb.apu.lf_div;
        if (!gb.cgb_double_speed and gb.during_div_write) {
            gb.apu.square_sweep_calculate_countdown_reload_timer = 1;
        }
        gb.apu.unshifted_sweep = (nr10 & 0x7) == 0;
        gb.apu.square_sweep_countdown = ((nr10 >> 4) & 7) ^ 7;
        if (gb.apu.square_sweep_calculate_countdown == 0) {
            gb.apu.square_sweep_instant_calculation_done = true;
        }
    }
}

pub fn delayedEnvelopeTick(gb: *GB) void {
    gb.apu.pending_envelope_tick = false;
    if (!gb.apu.global_enable) return;

    apuRun(gb, true);
    gb.apu.pcm_mask[0] = 0xFF;
    gb.apu.pcm_mask[1] = 0xFF;

    inline for (SQUARE_1..SQUARE_2 + 1) |i| {
        if (gb.apu.square_channels[i].envelope_clock.clock) {
            tickSquareEnvelope(gb, i);
        }
    }
    if (gb.apu.noise_channel.envelope_clock.clock) {
        tickNoiseEnvelope(gb);
    }
}

pub fn divEvent(gb: *GB) void {
    apuRun(gb, true);
    gb.apu.pcm_mask[0] = 0xFF;
    gb.apu.pcm_mask[1] = 0xFF;

    if (!gb.apu.global_enable) return;
    if (gb.apu.skip_div_event == SKIP_DIV_EVENT_SKIP) {
        gb.apu.skip_div_event = SKIP_DIV_EVENT_SKIPPED;
        return;
    }
    if (gb.apu.skip_div_event == SKIP_DIV_EVENT_SKIPPED) {
        gb.apu.skip_div_event = SKIP_DIV_EVENT_INACTIVE;
    } else {
        gb.apu.div_divider +%= 1;
    }

    if ((gb.apu.div_divider & 7) == 7) {
        inline for (SQUARE_1..SQUARE_2 + 1) |i| {
            const ch = &gb.apu.square_channels[i];
            if (!ch.envelope_clock.clock) {
                ch.volume_countdown -%= 1;
                ch.volume_countdown &= 7;
            }
        }
        if (!gb.apu.noise_channel.envelope_clock.clock) {
            gb.apu.noise_channel.volume_countdown -%= 1;
            gb.apu.noise_channel.volume_countdown &= 7;
        }
    }

    if (gb.cgb_double_speed and (gb.model == gbm.MODEL_CGB_D or gb.model == gbm.MODEL_CGB_E)) {
        gb.apu.pending_envelope_tick = true;
    } else {
        inline for (SQUARE_1..SQUARE_2 + 1) |i| {
            if (gb.apu.square_channels[i].envelope_clock.clock) {
                tickSquareEnvelope(gb, i);
            }
        }
        if (gb.apu.noise_channel.envelope_clock.clock) {
            tickNoiseEnvelope(gb);
        }
    }

    if ((gb.apu.div_divider & 1) == 1) {
        inline for (SQUARE_1..SQUARE_2 + 1) |i| {
            const ch = &gb.apu.square_channels[i];
            if (ch.length_enabled) {
                if (ch.pulse_length != 0) {
                    ch.pulse_length -= 1;
                    if (ch.pulse_length == 0) {
                        gb.apu.is_active[i] = false;
                        updateSample(gb, i, 0, 0);
                    }
                }
            }
        }

        if (gb.apu.wave_channel.length_enabled) {
            if (gb.apu.wave_channel.pulse_length != 0) {
                gb.apu.wave_channel.pulse_length -= 1;
                if (gb.apu.wave_channel.pulse_length == 0) {
                    // The AGB-only (model > CGB_E) sample byte reload is not reachable.
                    gb.apu.is_active[WAVE] = false;
                    updateSample(gb, WAVE, 0, 0);
                }
            }
        }

        if (gb.apu.noise_channel.length_enabled) {
            if (gb.apu.noise_channel.pulse_length != 0) {
                gb.apu.noise_channel.pulse_length -= 1;
                if (gb.apu.noise_channel.pulse_length == 0) {
                    gb.apu.is_active[NOISE] = false;
                    updateSample(gb, NOISE, 0, 0);
                }
            }
        }
    }

    if ((gb.apu.div_divider & 3) == 3) {
        gb.apu.square_sweep_countdown +%= 1;
        gb.apu.square_sweep_countdown &= 7;
        triggerSweepCalculation(gb);
    }
}

pub fn divSecondaryEvent(gb: *GB) void {
    apuRun(gb, true);
    gb.apu.pcm_mask[0] = 0xFF;
    gb.apu.pcm_mask[1] = 0xFF;

    if (!gb.apu.global_enable) return;
    inline for (SQUARE_1..SQUARE_2 + 1) |i| {
        const nrx2 = gb.io_registers[if (i == SQUARE_1) gbm.IO_NR12 else gbm.IO_NR22];
        const ch = &gb.apu.square_channels[i];
        if (gb.apu.is_active[i] and ch.volume_countdown == 0) {
            ch.volume_countdown = nrx2 & 7;
            setEnvelopeClock(&ch.envelope_clock, ch.volume_countdown != 0, (nrx2 & 8) != 0, ch.current_volume);
        }
    }

    if (gb.apu.is_active[NOISE] and gb.apu.noise_channel.volume_countdown == 0) {
        const nr42 = gb.io_registers[gbm.IO_NR42];
        gb.apu.noise_channel.volume_countdown = nr42 & 7;
        setEnvelopeClock(&gb.apu.noise_channel.envelope_clock, gb.apu.noise_channel.volume_countdown != 0, (nr42 & 8) != 0, gb.apu.noise_channel.current_volume);
    }
}

fn updateLfsr(gb: *GB, cycles_offset: u32) void {
    gb.apu.noise_channel.current_lfsr_sample = (gb.apu.noise_channel.lfsr & 1) != 0;
    if (gb.apu.is_active[NOISE]) {
        updateSample(gb, NOISE, if (gb.apu.noise_channel.current_lfsr_sample) gb.apu.noise_channel.current_volume else 0, cycles_offset);
    }
}

inline fn lfsrFeedback(gb: *GB) bool {
    const lfsr = gb.apu.noise_channel.lfsr;
    return ((lfsr ^ (lfsr >> 1) ^ 1) & 1) != 0;
}

fn shiftLfsrWithFeedback(gb: *GB, cycles_offset: u32, new_high_bit: bool) void {
    gb.apu.lfsr_bit_7_before_step = (gb.apu.noise_channel.lfsr & 0x80) != 0;
    const high_bit_mask: u16 = if (gb.apu.noise_channel.narrow) 0x4040 else 0x4000;
    gb.apu.noise_channel.lfsr >>= 1;

    if (new_high_bit) {
        gb.apu.noise_channel.lfsr |= high_bit_mask;
    } else {
        // This code is not redundent, it's relevant when switching LFSR widths
        gb.apu.noise_channel.lfsr &= ~high_bit_mask;
    }

    updateLfsr(gb, cycles_offset);
    gb.apu.lfsr_stepped_in_narrow = gb.apu.noise_channel.narrow;
}

fn stepLfsr(gb: *GB, cycles_offset: u32) void {
    shiftLfsrWithFeedback(gb, cycles_offset, lfsrFeedback(gb));
}

fn clockLfsr(gb: *GB, cycles_offset: u32) void {
    shiftLfsrWithFeedback(gb, cycles_offset, if (!gb.isCgb()) gb.apu.noise_feedback_latch else lfsrFeedback(gb));
}

fn readWaveSampleBus(gb: *GB) u8 {
    if (!gb.isCgb() and !gb.apu.is_active[WAVE] and gb.apu.wave_channel.enable and gb.apu.wave_channel.pulsed) {
        return 0xFF;
    }
    return gb.io_registers[gbm.IO_WAV_START + (gb.address_bus & 0xF)];
}

const edge_sample_indices = [4]u8{ 7, 7, 5, 1 };

pub fn apuRun(gb: *GB, force_arg: bool) void {
    const clock_rate: u32 = gb.clock_rate;
    const orig_force = force_arg;
    var force = force_arg;

    restart: while (true) {
        var cycles: u16 = gb.apu.apu_cycles;

        if (force or
            (@as(u32, cycles) + gb.apu_output.cycles_since_render >= gb.apu_output.max_cycles_per_sample) or
            (gb.apu_output.sample_cycles >= clock_rate) or
            (gb.apu.square_sweep_calculate_countdown != 0 or gb.apu.channel_1_restart_hold != 0 or gb.apu.square_sweep_calculate_countdown_reload_timer != 0) or
            (gb.apu.wave_channel.bugged_read_countdown != 0 or (gb.apu.wave_channel.enable and gb.apu.wave_channel.pulsed)))
        {
            force = true;
        }
        if (!force) {
            return;
        }

        // Force renders to never be more than max_cycles_per_sample apart by spliting runs.
        while (@as(u32, cycles) + gb.apu_output.cycles_since_render > gb.apu_output.max_cycles_per_sample) {
            if (gb.apu_output.cycles_since_render > gb.apu_output.max_cycles_per_sample) break;

            gb.apu.apu_cycles = @truncate(gb.apu_output.max_cycles_per_sample - gb.apu_output.cycles_since_render);

            if (gb.apu.apu_cycles != 0) {
                cycles -%= gb.apu.apu_cycles;
                apuRun(gb, true);
                if (!orig_force) {
                    force = false;
                    gb.apu.apu_cycles = cycles;
                    continue :restart;
                }
                continue;
            }

            if (gb.apu_output.sample_cycles >= clock_rate) {
                gb.apu_output.sample_cycles -= clock_rate;
                render(gb);
            }
            break;
        }

        gb.apu.apu_cycles = 0;
        if (cycles == 0) {
            // This can happen in pre-CGB stop mode
            while (gb.apu_output.sample_cycles >= clock_rate) {
                gb.apu_output.sample_cycles -= clock_rate;
                render(gb);
            }
            return;
        }

        runCycles(gb, cycles, clock_rate);
        return;
    }
}

fn runCycles(gb: *GB, cycles_arg: u16, clock_rate: u32) void {
    var cycles = cycles_arg;
    const apu_state = &gb.apu;

    if (apu_state.wave_channel.bugged_read_countdown != 0) {
        var cycles_left: u16 = cycles;
        while (cycles_left != 0) {
            cycles_left -= 1;
            apu_state.wave_channel.bugged_read_countdown -%= 1;
            if (apu_state.wave_channel.bugged_read_countdown == 0) {
                apu_state.wave_channel.current_sample_byte = readWaveSampleBus(gb);
                if (apu_state.is_active[WAVE]) {
                    updateWaveSample(gb, 0);
                }
                break;
            }
        }
    }

    var start_ch4 = false;
    if (!gb.stopped or gb.isCgb()) {
        const noise = &apu_state.noise_channel;
        if (noise.dmg_delayed_start != 0) {
            if (noise.dmg_delayed_start == cycles) {
                noise.dmg_delayed_start = 0;
                start_ch4 = true;
            } else if (noise.dmg_delayed_start > cycles) {
                noise.dmg_delayed_start -= @truncate(cycles);
            } else {
                // Split it into two
                cycles -= noise.dmg_delayed_start;
                apu_state.apu_cycles = noise.dmg_delayed_start;
                apuRun(gb, true);
            }
        }
        // To align the square signal to 1MHz
        apu_state.lf_div ^= @as(u8, @truncate(cycles & 1));
        noise.alignment +%= @truncate(cycles);

        var sweep_cycles: u32 = cycles / 2;
        if ((cycles & 1) != 0 and apu_state.lf_div == 0) {
            sweep_cycles += 1;
        }

        if (apu_state.square_sweep_calculate_countdown_reload_timer > sweep_cycles) {
            apu_state.square_sweep_calculate_countdown_reload_timer -= @truncate(sweep_cycles);
            sweep_cycles = 0;
        } else {
            if (apu_state.square_sweep_calculate_countdown_reload_timer != 0 and apu_state.square_sweep_calculate_countdown == 0 and apu_state.square_sweep_instant_calculation_done) {
                sweepCalculationDone(gb, cycles);
            }
            apu_state.square_sweep_instant_calculation_done = false;
            sweep_cycles -= apu_state.square_sweep_calculate_countdown_reload_timer;
            apu_state.square_sweep_calculate_countdown_reload_timer = 0;
        }

        if (apu_state.square_sweep_calculate_countdown != 0 and
            ((gb.io_registers[gbm.IO_NR10] & 7) != 0 or apu_state.unshifted_sweep))
        {
            if (apu_state.square_sweep_calculate_countdown > sweep_cycles) {
                apu_state.square_sweep_calculate_countdown -= @truncate(sweep_cycles);
            } else {
                apu_state.square_sweep_calculate_countdown = 0;
                sweepCalculationDone(gb, cycles);
            }
        }

        if (apu_state.channel_1_restart_hold != 0) {
            if (apu_state.channel_1_restart_hold > cycles) {
                apu_state.channel_1_restart_hold -= @truncate(cycles);
            } else {
                apu_state.channel_1_restart_hold = 0;
            }
        }

        inline for (SQUARE_1..SQUARE_2 + 1) |i| {
            if (apu_state.is_active[i] or (!gb.isCgb() and apu_state.square_clock_active[i])) {
                const ch = &apu_state.square_channels[i];
                var cycles_left: u16 = cycles;
                if (ch.delay != 0) {
                    if (ch.delay < cycles_left) {
                        ch.delay = 0;
                    } else {
                        ch.delay -= @truncate(cycles_left);
                    }
                }
                while (cycles_left > ch.sample_countdown) {
                    cycles_left -%= ch.sample_countdown +% 1;
                    ch.sample_countdown = (ch.sample_length ^ 0x7FF) *% 2 +% 1;
                    ch.current_sample_index +%= 1;
                    ch.current_sample_index &= 0x7;
                    const duty: u8 = gb.io_registers[if (i == SQUARE_1) gbm.IO_NR11 else gbm.IO_NR21] >> 6;
                    apu_state.square_duty_output[i] = duties[ch.current_sample_index + duty * 8] != 0;
                    ch.sample_surpressed = false;
                    if (cycles_left == 0 and apu_state.samples[i] == 0) {
                        apu_state.pcm_mask[0] &= if (i == SQUARE_1) 0xF0 else 0x0F;
                    }
                    ch.did_tick = true;
                    if (apu_state.is_active[i]) {
                        updateSquareSample(gb, i, cycles - cycles_left);
                    }

                    const edge_sample_index = edge_sample_indices[duty];
                    if (ch.current_sample_index == edge_sample_index) {
                        gb.apu_output.edge_triggered[i] = true;
                    }
                }
                ch.just_reloaded = cycles_left == 0;
                if (cycles_left != 0) {
                    ch.sample_countdown -= cycles_left;
                }
            }
        }

        const wave = &apu_state.wave_channel;
        wave.wave_form_just_read = false;
        if (apu_state.is_active[WAVE]) {
            var cycles_left: u16 = cycles;
            while (cycles_left > wave.sample_countdown) {
                cycles_left -%= wave.sample_countdown +% 1;
                wave.sample_countdown = wave.sample_length ^ 0x7FF;
                wave.current_sample_index +%= 1;
                wave.current_sample_index &= 0x1F;
                wave.current_sample_byte = gb.io_registers[gbm.IO_WAV_START + (wave.current_sample_index >> 1)];
                updateWaveSample(gb, cycles - cycles_left);
                wave.wave_form_just_read = true;
                if (wave.current_sample_index == 0) {
                    gb.apu_output.edge_triggered[WAVE] = true;
                }
            }
            if (cycles_left != 0) {
                wave.sample_countdown -= cycles_left;
                wave.wave_form_just_read = false;
            }
        } else if (wave.enable and wave.pulsed) {
            var cycles_left: u16 = cycles;
            while (cycles_left > wave.sample_countdown) {
                cycles_left -%= wave.sample_countdown +% 1;
                wave.sample_countdown = wave.sample_length ^ 0x7FF;
                if (cycles_left != 0) {
                    wave.current_sample_byte = readWaveSampleBus(gb);
                } else {
                    wave.bugged_read_countdown = 1;
                }
            }
            if (cycles_left != 0) {
                wave.sample_countdown -= cycles_left;
            }
            if (wave.sample_countdown == 0) {
                wave.bugged_read_countdown = 2;
            }
        }

        if (apu_state.noise_counter_active or apu_state.noise_background_counter_active) {
            var cycles_left: u16 = cycles;
            var divisor: u32 = @as(u32, gb.io_registers[gbm.IO_NR43] & 0x07) << 2;
            if (divisor == 0) divisor = 2;
            if (noise.counter_countdown == 0) {
                noise.counter_countdown = @truncate(divisor);
            }
            while (cycles_left >= noise.counter_countdown) {
                cycles_left -= noise.counter_countdown;
                noise.counter_countdown = @truncate(divisor);
                const mask: u16 = @as(u16, 1) << @intCast(gb.io_registers[gbm.IO_NR43] >> 4);
                const old_bit = (noise.counter & mask) != 0;
                noise.counter +%= 1;
                noise.counter &= 0x3FFF;
                noise.did_step_counter = true;
                const new_bit = (noise.counter & mask) != 0;

                if (!gb.isCgb() and old_bit and !new_bit and apu_state.is_active[NOISE]) {
                    apu_state.noise_feedback_latch = lfsrFeedback(gb);
                }

                // Step LFSR
                if (new_bit and !old_bit and apu_state.is_active[NOISE]) {
                    if (cycles_left == 0 and apu_state.samples[NOISE] == 0 and !gb.cgb_double_speed) {
                        apu_state.pcm_mask[1] &= 0x0F;
                    }
                    clockLfsr(gb, cycles - cycles_left);
                }
            }
            if (cycles_left != 0) {
                if (apu_state.noise_counter_active or apu_state.noise_background_counter_active) {
                    noise.counter_countdown -%= @truncate(cycles_left);
                    noise.countdown_reloaded = false;
                }
            } else {
                noise.countdown_reloaded = true;
                gb.apu_output.edge_triggered[NOISE] = true;
            }
        }
    }

    if (gb.apu_output.sample_rate != 0) {
        gb.apu_output.cycles_since_render +%= cycles;
        gb.apu_output.sample_fraction +%= sampleFractionMultiply(gb, cycles);

        if (gb.apu_output.sample_cycles >= clock_rate) {
            gb.apu_output.sample_cycles -= clock_rate;
            render(gb);
        }
    }
    if (start_ch4) {
        apuWrite(gb, gbm.IO_NR44, gb.io_registers[gbm.IO_NR44] | 0x80);
    }
}

fn apuInit(gb: *GB) void {
    gb.apu = .{};
    gb.apu.apu_cycles_in_2mhz = true;
    gb.apu.lf_div = 1;
    gb.apu.wave_channel.shift = 4;
    // APU glitch: When turning the APU on while DIV's bit 4 (or 5 in double speed mode) is on,
    // the first DIV/APU event is skipped.
    if ((gb.div_counter & @as(u16, if (gb.cgb_double_speed) 0x2000 else 0x1000)) != 0) {
        gb.apu.skip_div_event = SKIP_DIV_EVENT_SKIP;
        gb.apu.div_divider = 1;
    }
    gb.apu.square_channels[SQUARE_1].sample_countdown = 0xFFFF;
    gb.apu.square_channels[SQUARE_2].sample_countdown = 0xFFFF;
}

const read_mask = blk: {
    var m: [(gbm.IO_WAV_END - gbm.IO_NR10 + 1)]u8 = @splat(0);
    const head = [_]u8{
        // NRX0  NRX1  NRX2  NRX3  NRX4
        0x80, 0x3F, 0x00, 0xFF, 0xBF, // NR1X
        0xFF, 0x3F, 0x00, 0xFF, 0xBF, // NR2X
        0x7F, 0xFF, 0x9F, 0xFF, 0xBF, // NR3X
        0xFF, 0xFF, 0x00, 0x00, 0xBF, // NR4X
        0x00, 0x00, 0x70, 0xFF, 0xFF, // NR5X
        0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, // Unused
    };
    for (head, 0..) |v, i| m[i] = v;
    break :blk m;
};

pub fn apuRead(gb: *GB, reg_arg: u8) u8 {
    var reg = reg_arg;
    apuRun(gb, true);
    if (reg == gbm.IO_NR52) {
        var value: u8 = 0;
        var i: usize = 0;
        while (i < N_CHANNELS) : (i += 1) {
            value >>= 1;
            if (gb.apu.is_active[i]) {
                value |= 0x8;
            }
        }
        if (gb.apu.global_enable) {
            value |= 0x80;
        }
        value |= 0x70;
        return value;
    }

    if (reg >= gbm.IO_WAV_START and reg <= gbm.IO_WAV_END and gb.apu.is_active[WAVE]) {
        if (!gb.isCgb() and !gb.apu.wave_channel.wave_form_just_read) {
            return 0xFF;
        }
        reg = gbm.IO_WAV_START + gb.apu.wave_channel.current_sample_index / 2;
    }

    return gb.io_registers[reg] | read_mask[reg - gbm.IO_NR10];
}

const nr10_corruption = [8]u8{ 7, 7, 5, 7, 3, 3, 5, 7 };

fn nr10WriteGlitch(gb: *GB, value: u8) void {
    const a = &gb.apu;
    if (gb.model <= gbm.MODEL_CGB_C) {
        if (a.square_sweep_calculate_countdown_reload_timer == 1 and a.lf_div == 0) {
            if (gb.cgb_double_speed) {
                a.square_sweep_calculate_countdown = nr10_corruption[a.square_sweep_calculate_countdown & 7];
            }
        } else if (a.square_sweep_calculate_countdown_reload_timer > 1) {
            if (gb.cgb_double_speed) {
                a.square_sweep_calculate_countdown = value & 7;
            }
        } else if (a.square_sweep_calculate_countdown != 0) {
            var should_zombie_step = false;
            if ((gb.io_registers[gbm.IO_NR10] & 7) == 0) {
                should_zombie_step = (a.lf_div ^ @intFromBool(gb.cgb_double_speed)) != 0;
            } else if (gb.cgb_double_speed and a.square_sweep_calculate_countdown == 1) {
                should_zombie_step = true;
            }

            if (should_zombie_step) {
                a.square_sweep_calculate_countdown -= 1;
                if (a.square_sweep_calculate_countdown <= 1) {
                    a.square_sweep_calculate_countdown = 0;
                    sweepCalculationDone(gb, 0);
                }
            }
        }
    } else {
        if (a.square_sweep_calculate_countdown_reload_timer == 2) {
            // Countdown just reloaded, re-reload it
            a.square_sweep_calculate_countdown = value & 0x7;
            if (a.square_sweep_calculate_countdown == 0) {
                a.square_sweep_calculate_countdown_reload_timer = 0;
            }
        }
        if ((value & 7) != 0 and (gb.io_registers[gbm.IO_NR10] & 7) == 0 and a.lf_div == 0 and a.square_sweep_calculate_countdown > 1) {
            a.square_sweep_calculate_countdown -= 1;
            if (a.square_sweep_calculate_countdown == 0) {
                sweepCalculationDone(gb, 0);
            }
        }
    }
}

fn prepareNoiseStart(gb: *GB) void {
    const a = &gb.apu;
    const noise = &a.noise_channel;
    if (!gb.isCgb()) {
        a.noise_feedback_latch = false;
    }
    a.noise_counter_active = (gb.io_registers[gbm.IO_NR42] & 0xF8) != 0;
    const was_started_with_dac_disabled = a.noise_started_with_dac_disabled;
    a.noise_started_with_dac_disabled = !a.noise_counter_active;
    var divisor: u32 = gb.io_registers[gbm.IO_NR43] & 0x07;
    const was_background_counting = a.noise_background_counter_active;
    a.noise_background_counter_active = true;
    var instant_step = false;
    var div_1_glitch = false;

    if (divisor > 1 and noise.counter_countdown == 1) {
        noise.counter +%= 1;
        noise.counter &= 0x3FFF;
    } else if (divisor > 1 and noise.counter_countdown == 2 and a.is_active[NOISE] and gb.model <= gbm.MODEL_CGB_C and gb.cgb_double_speed) {
        noise.counter +%= 1;
        noise.counter &= 0x3FFF;
    } else if (noise.counter_countdown == 2 and (noise.alignment & 3) == 0 and a.is_active[NOISE]) {
        if (divisor == 0) {
            divisor = 8;
        } else if (divisor == 1) {
            if (!noise.did_step_counter) {
                div_1_glitch = true;
            }

            const mask: u16 = @as(u16, 1) << @intCast(gb.io_registers[gbm.IO_NR43] >> 4);
            const old_bit = (noise.counter & mask) != 0;
            noise.counter +%= 1;
            noise.counter &= 0x3FFF;
            const new_bit = (noise.counter & mask) != 0;

            if (new_bit and !old_bit) {
                instant_step = true;
            }
        }
    }
    noise.counter_countdown = if (divisor == 0) 6 else @truncate(divisor * 4 + 6);
    if ((noise.alignment & 1) != 0) {
        if (divisor == 0) {
            if (gb.model <= gbm.MODEL_CGB_C) {
                noise.counter_countdown +%= 1;
            } else if (was_background_counting) {
                noise.counter_countdown -%= 1;
            } else {
                noise.counter_countdown +%= 1;
            }
        } else {
            if ((noise.alignment & 2) != 0) {
                if (divisor == 1 and !a.is_active[NOISE]) {
                    noise.counter_countdown +%= 1;
                } else {
                    noise.counter_countdown -%= 3;
                }
            } else {
                noise.counter_countdown -%= 1;
                if (divisor == 1 and a.is_active[NOISE]) {
                    noise.counter_countdown -%= 4;
                }
            }
        }
    } else {
        if (divisor != 0) {
            if ((noise.alignment & 2) != 0) {
                if (gb.cgb_double_speed and gb.model <= gbm.MODEL_CGB_C and divisor == 1) {
                    noise.counter_countdown +%= 2;
                } else {
                    noise.counter_countdown -%= 2;
                }
            } else if (divisor > 1 and (!gb.cgb_double_speed or gb.model > gbm.MODEL_CGB_C)) {
                noise.counter_countdown -%= 4;
            } else if (divisor == 1 and a.is_active[NOISE] and (gb.io_registers[gbm.IO_NR43] & 0xf0) == 0) {
                noise.counter_countdown -%= 4;
            }
        } else if (gb.cgb_double_speed and gb.model <= gbm.MODEL_CGB_C) {
            noise.counter_countdown +%= 2;
        }
    }

    // Background counting glitches
    if (divisor > 1) {
        if (!a.noise_counter_active and (noise.alignment & 3) == 0) {
            noise.counter_countdown +%= 4;
        }
    } else {
        if (was_background_counting and !a.is_active[NOISE] and (noise.alignment & 3) == 0) {
            if (divisor == 0) {
                if (was_started_with_dac_disabled) {
                    noise.counter_countdown +%= 28;
                }
            } else {
                noise.counter_countdown -%= 4;
            }
        }
    }

    if (divisor == 0 and gb.model <= gbm.MODEL_CGB_C and was_background_counting and !a.is_active[NOISE] and gb.cgb_double_speed) {
        noise.counter_countdown -%= 1;
    }
    if (div_1_glitch) {
        noise.counter_countdown -%= 4;
    }

    if (divisor == 0 and a.is_active[NOISE] and (noise.alignment & 3) == 3) {
        noise.lfsr = 0x0055;
    } else {
        noise.lfsr = 0;
    }
    if (instant_step) {
        stepLfsr(gb, 0);
    }
}

/// Category 2 glitch map for CGB-E (octal designated initializers in C).
const nr43_cat2_glitch_map = blk: {
    var m: [64]u8 = @splat(0);
    m[0o02] = 4;
    m[0o03] = 2;
    m[0o04] = 2;
    m[0o05] = 2;
    m[0o12] = 2;
    m[0o13] = 4;
    m[0o14] = 2;
    m[0o15] = 2;
    m[0o20] = 1;
    m[0o21] = 2;
    m[0o23] = 1;
    m[0o24] = 5;
    m[0o25] = 3;
    m[0o34] = 2;
    m[0o35] = 2;
    m[0o41] = 2;
    m[0o42] = 2;
    m[0o43] = 2;
    m[0o50] = 6;
    m[0o52] = 2;
    m[0o53] = 2;
    break :blk m;
};

inline fn bitAt(value: u16, shift: u8) bool {
    return ((value >> @intCast(shift)) & 1) != 0;
}

fn nr43Write(gb: *GB, new: u8) void {
    const a = &gb.apu;
    const noise = &a.noise_channel;
    const old_narrow = noise.narrow;
    noise.narrow = (new & 8) != 0;
    const old = gb.io_registers[gbm.IO_NR43];
    gb.io_registers[gbm.IO_NR43] = new;

    if ((old & 0xF0) == (new & 0xF0)) return;

    var effective_counter: u16 = noise.counter;
    if (gb.model <= gbm.MODEL_CGB_C and noise.countdown_reloaded) {
        effective_counter |= (effective_counter -% 1) & 0x3FFF;
    }
    const old_bit = bitAt(effective_counter, old >> 4);

    const glitch_value: u8 = (old & 0x7F) | (new & 0x80);
    const glitch_bit = bitAt(effective_counter, glitch_value >> 4);
    const new_bit = bitAt(effective_counter, new >> 4);
    // force_glitch is only set on CGB-D and AGB models, which are not supported.
    const force_glitch = false;

    if (!gb.isCgb() and old_bit and !glitch_bit) {
        a.noise_feedback_latch = lfsrFeedback(gb);
    }

    // Step LFSR
    if ((old_bit == new_bit and new_bit != glitch_bit) or force_glitch) {
        if (new_bit) {
            // Category 1
            if (gb.model >= gbm.MODEL_CGB_E) {
                if ((new & 0x80) == 0) {
                    stepLfsr(gb, 0);
                } else {
                    // Only happens under this odd condition
                    const t1: u8 = (old >> 4) & 7;
                    const t2: u8 = (new >> 4) & 7;

                    if ((t1 ^ 7) + t2 > 7 or ((t1 ^ 7) & t2) != 0) {
                        // Copy bit 8 to bit 7
                        noise.lfsr &= ~@as(u16, 0x80);
                        noise.lfsr |= (noise.lfsr >> 1) & 0x80;

                        if ((t1 == 0 or t1 == 4) and t2 == 3) {
                            noise.lfsr &= (noise.lfsr >> 1) | 0x545;
                            updateLfsr(gb, 0);
                        } else if (t1 == 2 and t2 == 3) {
                            var mask: u16 = 0x555;
                            if ((noise.lfsr & 0xC) == 0xC) {
                                mask |= 8;
                            }
                            if ((noise.lfsr & 0xC00) == 0xC00) {
                                mask |= 0x800;
                            }
                            noise.lfsr &= (noise.lfsr >> 1) | mask;
                            updateLfsr(gb, 0);
                        }
                        if (!noise.narrow and old_narrow and a.lfsr_stepped_in_narrow) {
                            if (a.lfsr_bit_7_before_step) {
                                noise.lfsr |= 0x40;
                            } else {
                                noise.lfsr &= ~@as(u16, 0x40);
                            }
                        }
                        noise.lfsr |= @as(u16, if (noise.narrow) 0x4040 else 0x4000);
                        a.lfsr_stepped_in_narrow = noise.narrow;
                    }
                }
            }
            // The CGB-D glitch tables are not reachable with the supported models.
        } else {
            // Category 2
            if (gb.model >= gbm.MODEL_CGB_E) {
                const glitch: u8 = if ((new & 0x80) != 0) nr43_cat2_glitch_map[((old & 0x70) >> 1) | ((new & 0x70) >> 4)] else 0;
                switch (glitch) {
                    1, 6 => {
                        stepLfsr(gb, 0);
                        if (glitch == 6) {
                            if ((noise.narrow and ((noise.lfsr & 0x71) == 0x20)) or
                                (noise.lfsr & 0x71) == 0x61)
                            {
                                noise.lfsr &= ~@as(u16, 0x20);
                            }
                            if ((noise.lfsr & 0x7001) == 0x2000 or
                                (noise.lfsr & 0x7001) == 0x6001)
                            {
                                noise.lfsr &= ~@as(u16, 0x2000);
                            }
                        }
                        if ((noise.lfsr & 0x3) == 2) {
                            noise.lfsr &= ~@as(u16, 2);
                        }
                    },
                    2 => {
                        const prev = noise.lfsr;
                        stepLfsr(gb, 0);
                        noise.lfsr &= prev | 1;
                    },
                    5, 3 => {
                        if (glitch == 5) {
                            if ((noise.lfsr & 0x3) == 2) {
                                noise.lfsr &= if (noise.narrow) ~@as(u16, 0x4040) else ~@as(u16, 0x4000);
                            }
                            if ((noise.lfsr & 0x19) == 8) {
                                noise.lfsr &= ~@as(u16, 8);
                            }
                        }
                        // case 3:
                        noise.lfsr &= ~@as(u16, 1);
                        noise.lfsr |= (noise.lfsr >> 1) & 1;

                        updateLfsr(gb, 0);
                        a.lfsr_stepped_in_narrow = noise.narrow;
                    },
                    4 => {
                        const prev = noise.lfsr;
                        stepLfsr(gb, 0);
                        noise.lfsr &= prev | (if (noise.narrow) ~@as(u16, 0x2022) else ~@as(u16, 0x2002));
                    },
                    else => {
                        stepLfsr(gb, 0);
                    },
                }
            } else {
                clockLfsr(gb, 0);
            }
        }
    } else if (!old_bit and new_bit) {
        if (gb.model <= gbm.MODEL_CGB_C) {
            const previous_narrow = noise.narrow;
            noise.narrow = true;
            clockLfsr(gb, 0);
            noise.narrow = previous_narrow;
            if ((new & 0xf0) <= 0x20 and glitch_bit and (effective_counter & 8) == 0) {
                stepLfsr(gb, 0);
                noise.lfsr &= ~@as(u16, if (noise.narrow) 0x4040 else 0x4000);
                noise.lfsr |= (noise.lfsr & @as(u16, if (noise.narrow) 0x2020 else 0x2000)) << 1;
            }
        } else {
            stepLfsr(gb, 0);
        }
    } else if (gb.model <= gbm.MODEL_CGB_C) {
        if ((new & 0xf0) <= 0x20 and !glitch_bit and !new_bit and !old_bit and (effective_counter & 8) != 0) {
            stepLfsr(gb, 0);
        }
    }
    if (!gb.isCgb() and glitch_bit and !new_bit) {
        a.noise_feedback_latch = lfsrFeedback(gb);
    }
}

pub fn apuWrite(gb: *GB, reg_arg: u8, value_arg: u8) void {
    var reg = reg_arg;
    var value = value_arg;
    apuRun(gb, true);
    if (!gb.apu.global_enable and reg != gbm.IO_NR52 and reg < gbm.IO_WAV_START and (gb.isCgb() or
        (reg != gbm.IO_NR11 and
        reg != gbm.IO_NR21 and
        reg != gbm.IO_NR31 and
        reg != gbm.IO_NR41)))
    {
        return;
    }

    if (reg >= gbm.IO_WAV_START and reg <= gbm.IO_WAV_END and gb.apu.is_active[WAVE]) {
        if (!gb.isCgb() and !gb.apu.wave_channel.wave_form_just_read) {
            return;
        }
        reg = gbm.IO_WAV_START + gb.apu.wave_channel.current_sample_index / 2;
    }

    var reconnect_dac = false;
    if (!gb.isCgb() and
        (reg == gbm.IO_NR12 or reg == gbm.IO_NR22 or reg == gbm.IO_NR30 or reg == gbm.IO_NR42))
    {
        reconnect_dac = true;
        inline for (0..N_CHANNELS) |i| {
            reconnect_dac = reconnect_dac and !isDacEnabled(gb, i);
        }
    }

    switch (reg) {
        // Globals
        gbm.IO_NR50, gbm.IO_NR51 => {
            gb.io_registers[reg] = value;
            var i: usize = N_CHANNELS;
            while (i > 0) {
                i -= 1;
                updateSampleInternal(gb, i, @bitCast(gb.apu.samples[i]), 0, true);
            }
        },
        gbm.IO_NR52 => {
            const old_pulse_lengths = [4]u8{
                @truncate(gb.apu.square_channels[0].pulse_length),
                @truncate(gb.apu.square_channels[1].pulse_length),
                @truncate(gb.apu.wave_channel.pulse_length),
                @truncate(gb.apu.noise_channel.pulse_length),
            };
            if ((value & 0x80) != 0 and !gb.apu.global_enable) {
                apuInit(gb);
                gb.apu.global_enable = true;
            } else if ((value & 0x80) == 0 and gb.apu.global_enable) {
                var i: usize = N_CHANNELS;
                while (i > 0) {
                    i -= 1;
                    updateSample(gb, i, 0, 0);
                }
                gb.apu = .{};
                @memset(gb.io_registers[gbm.IO_NR10..gbm.IO_WAV_START], 0);
                gb.apu.global_enable = false;
                gb.apu.apu_cycles_in_2mhz = true;
            }

            if (!gb.isCgb() and (value & 0x80) != 0) {
                gb.apu.square_channels[0].pulse_length = old_pulse_lengths[0];
                gb.apu.square_channels[1].pulse_length = old_pulse_lengths[1];
                gb.apu.wave_channel.pulse_length = old_pulse_lengths[2];
                gb.apu.noise_channel.pulse_length = old_pulse_lengths[3];
            }
        },

        // Square channels
        gbm.IO_NR10 => {
            if (gb.apu.square_sweep_calculate_countdown != 0 or gb.apu.square_sweep_calculate_countdown_reload_timer != 0) {
                nr10WriteGlitch(gb, value);
            }
            var old_negate = (gb.io_registers[gbm.IO_NR10] & 8) != 0;
            gb.io_registers[gbm.IO_NR10] = value;
            if (gb.model <= gbm.MODEL_CGB_C) {
                old_negate = true;
            }
            if (@as(u32, gb.apu.shadow_sweep_sample_length) + gb.apu.channel1_completed_addend + @intFromBool(old_negate) > 0x7FF and
                (value & 8) == 0)
            {
                gb.apu.is_active[SQUARE_1] = false;
                updateSample(gb, SQUARE_1, 0, 0);
            }
            triggerSweepCalculation(gb);
        },

        gbm.IO_NR11, gbm.IO_NR21 => {
            const index: usize = if (reg == gbm.IO_NR21) SQUARE_2 else SQUARE_1;
            gb.apu.square_channels[index].pulse_length = 0x40 - @as(u16, value & 0x3F);
            if (!gb.apu.global_enable) {
                value &= 0x3F;
            }
        },

        gbm.IO_NR12, gbm.IO_NR22 => {
            const index: usize = if (reg == gbm.IO_NR22) SQUARE_2 else SQUARE_1;
            if ((value & 0xF8) == 0) {
                // This disables the DAC
                gb.io_registers[reg] = value;
                gb.apu.is_active[index] = false;
                gb.apu.square_clock_active[index] = false;
                updateSample(gb, index, 0, 0);
            } else if (gb.apu.is_active[index]) {
                const ch = &gb.apu.square_channels[index];
                nrx2Glitch(gb, &ch.current_volume, value, gb.io_registers[reg], &ch.volume_countdown, &ch.envelope_clock);
                updateSquareSample(gb, index, 0);
            }
        },

        gbm.IO_NR13, gbm.IO_NR23 => {
            const index: usize = if (reg == gbm.IO_NR23) SQUARE_2 else SQUARE_1;
            const ch = &gb.apu.square_channels[index];
            ch.sample_length &= ~@as(u16, 0xFF);
            ch.sample_length |= value & 0xFF;
            if (ch.just_reloaded) {
                ch.sample_countdown = (ch.sample_length ^ 0x7FF) * 2 + 1;
            }
        },

        gbm.IO_NR14, gbm.IO_NR24 => writeNrx4Square(gb, reg, value),

        // Wave channel
        gbm.IO_NR30 => {
            const wave = &gb.apu.wave_channel;
            wave.enable = (value & 0x80) != 0;
            if (!wave.enable) {
                wave.pulsed = false;
                if (gb.apu.is_active[WAVE]) {
                    if (wave.sample_countdown == 0) {
                        wave.current_sample_byte = gb.io_registers[gbm.IO_WAV_START + (gb.registers[gbm.PC] & 0xF)];
                    } else if (wave.wave_form_just_read and gb.model <= gbm.MODEL_CGB_C) {
                        wave.current_sample_byte = gb.io_registers[gbm.IO_WAV_START + (gbm.IO_NR30 & 0xF)];
                    }
                }
                gb.apu.is_active[WAVE] = false;
                updateSample(gb, WAVE, 0, 0);
            }
        },
        gbm.IO_NR31 => {
            gb.apu.wave_channel.pulse_length = 0x100 - @as(u16, value);
        },
        gbm.IO_NR32 => {
            gb.apu.wave_channel.shift = ([4]u8{ 4, 0, 1, 2 })[(value >> 5) & 3];
            if (gb.apu.is_active[WAVE]) {
                updateWaveSample(gb, 0);
            }
        },
        gbm.IO_NR33 => {
            const wave = &gb.apu.wave_channel;
            wave.sample_length &= ~@as(u16, 0xFF);
            wave.sample_length |= value & 0xFF;
            if (wave.bugged_read_countdown == 1) {
                wave.sample_countdown = wave.sample_length ^ 0x7FF;
            }
        },
        gbm.IO_NR34 => writeNr34(gb, value),

        // Noise channel
        gbm.IO_NR41 => {
            gb.apu.noise_channel.pulse_length = 0x40 - @as(u16, value & 0x3F);
        },

        gbm.IO_NR42 => {
            const noise = &gb.apu.noise_channel;
            if ((value & 0xF8) == 0) {
                // This disables the DAC
                if (gb.apu.is_active[NOISE] and (gb.io_registers[gbm.IO_NR43] & 7) != 0) {
                    if (noise.counter_countdown <= 2) {
                        noise.counter +%= 1;
                    }
                    gb.apu.noise_background_counter_active = false;
                }
                if (!gb.isCgb()) {
                    gb.apu.noise_background_counter_active = false;
                }

                gb.io_registers[reg] = value;
                gb.apu.is_active[NOISE] = false;
                updateSample(gb, NOISE, 0, 0);
                gb.apu.noise_counter_active = false;
            } else if (gb.apu.is_active[NOISE]) {
                nrx2Glitch(gb, &noise.current_volume, value, gb.io_registers[reg], &noise.volume_countdown, &noise.envelope_clock);
                updateSample(gb, NOISE, if (noise.current_lfsr_sample) noise.current_volume else 0, 0);
            }
        },

        gbm.IO_NR43 => {
            const noise = &gb.apu.noise_channel;
            if (noise.countdown_reloaded) {
                var divisor: u32 = @as(u32, value & 0x07) << 2;
                if (divisor == 0) divisor = 2;
                const table: [4]u8 = if (gb.model > gbm.MODEL_CGB_C) .{ 2, 1, 0, 3 } else .{ 2, 1, 4, 3 };
                noise.counter_countdown = @truncate(divisor + (if (divisor == 2) 0 else table[noise.alignment & 3]));
            }
            if (gb.model <= gbm.MODEL_CGB_C) {
                if (noise.countdown_reloaded) {
                    const old_bit = bitAt(noise.counter, gb.io_registers[gbm.IO_NR43] >> 4);
                    const glitch_bit = bitAt(noise.counter, 7);
                    const new_bit = bitAt(noise.counter, value >> 4);

                    if (!old_bit and new_bit and glitch_bit) {
                        const previous_counter: u16 = (noise.counter -% 1) & 0x3FFF;
                        const old_bit2 = bitAt(previous_counter, gb.io_registers[gbm.IO_NR43] >> 4);
                        const glitch_bit2 = bitAt(previous_counter, 7);
                        const new_bit2 = bitAt(previous_counter, value >> 4);
                        if (old_bit2 and !new_bit2 and glitch_bit2) {
                            stepLfsr(gb, 0);
                        }
                    }
                }
                nr43Write(gb, 0xff);
            }
            nr43Write(gb, value);
        },

        gbm.IO_NR44 => {
            const noise = &gb.apu.noise_channel;
            if ((value & 0x80) != 0) {
                noise.envelope_clock.locked = false;
                noise.envelope_clock.clock = false;
                if (!gb.isCgb() and (noise.alignment & 3) != 0) {
                    noise.dmg_delayed_start = 6;
                } else {
                    noise.lfsr = 0;
                    prepareNoiseStart(gb);

                    noise.current_volume = gb.io_registers[gbm.IO_NR42] >> 4;
                    noise.current_lfsr_sample = false;
                    noise.volume_countdown = gb.io_registers[gbm.IO_NR42] & 7;
                    noise.did_step_counter = (noise.alignment & 3) == 2;

                    if ((gb.io_registers[gbm.IO_NR42] & 0xF8) != 0) {
                        gb.apu.is_active[NOISE] = true;
                        updateSample(gb, NOISE, 0, 0);
                    }

                    if (noise.pulse_length == 0) {
                        noise.pulse_length = 0x40;
                        noise.length_enabled = false;
                    }
                }
            }

            // APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once.
            if ((value & 0x40) != 0 and
                !noise.length_enabled and
                (gb.apu.div_divider & 1) != 0 and
                noise.pulse_length != 0)
            {
                noise.pulse_length -= 1;
                if (noise.pulse_length == 0) {
                    if ((value & 0x80) != 0) {
                        noise.pulse_length = 0x3F;
                    } else {
                        gb.apu.is_active[NOISE] = false;
                        updateSample(gb, NOISE, 0, 0);
                    }
                }
            }
            noise.length_enabled = (value & 0x40) != 0;
        },
        else => {},
    }
    gb.io_registers[reg] = value;
    if (reconnect_dac) {
        inline for (0..N_CHANNELS) |i| {
            if (isDacEnabled(gb, i)) {
                gb.apu_output.dac_discharge[i] = 1;
            }
        }
    }
}

fn writeNrx4Square(gb: *GB, reg: u8, value: u8) void {
    const index: usize = if (reg == gbm.IO_NR24) SQUARE_2 else SQUARE_1;
    const a = &gb.apu;
    const ch = &a.square_channels[index];
    const was_active = a.is_active[index];
    const is_cgb_de = gb.model == gbm.MODEL_CGB_E or gb.model == gbm.MODEL_CGB_D;
    const nrx2_reg: u8 = if (index == SQUARE_1) gbm.IO_NR12 else gbm.IO_NR22;

    if ((value & 0x80) == 0 and a.is_active[index] and (gb.io_registers[reg] & 0x7) == 7 and (value & 7) != 7) {
        if (is_cgb_de or (ch.sample_countdown & 1) != 0) {
            if (ch.did_tick and
                ch.sample_countdown >> 1 == (ch.sample_length ^ 0x7FF))
            {
                ch.current_sample_index -%= 1;
                ch.current_sample_index &= 7;
                ch.sample_surpressed = false;
            }
        }
    }

    const old_sample_length = ch.sample_length;
    ch.sample_length &= 0xFF;
    ch.sample_length |= @as(u16, value & 7) << 8;
    if (ch.just_reloaded) {
        ch.sample_countdown = (ch.sample_length ^ 0x7FF) * 2 + 1;
    }
    if ((value & 0x80) != 0) {
        a.square_clock_active[index] = (gb.io_registers[nrx2_reg] & 0xF8) != 0;
        ch.envelope_clock.locked = false;
        ch.envelope_clock.clock = false;
        ch.did_tick = false;
        var force_unsurpressed = false;
        if (!a.is_active[index]) {
            if (is_cgb_de) {
                const t: i32 = @divTrunc(@as(i32, ch.sample_countdown) - @as(i32, ch.delay), 2);
                if ((value & 4) == 0 and (t & 0x400) == 0) {
                    ch.current_sample_index +%= 1;
                    ch.current_sample_index &= 0x7;
                    force_unsurpressed = true;
                }
            }
            const lf_div: i32 = a.lf_div;
            const sign: i32 = if (gb.model < gbm.MODEL_CGB_D and gb.cgb_double_speed) 1 else -1;
            ch.delay = @truncate(@as(u32, @bitCast(6 + lf_div * sign)));
            ch.sample_countdown = (ch.sample_length ^ 0x7FF) * 2 + ch.delay;
        } else {
            var extra_delay: u8 = 0;
            if (is_cgb_de) {
                const t: i32 = @divTrunc(@as(i32, ch.sample_countdown) - 1 - @as(i32, ch.delay), 2);
                if (!ch.just_reloaded and (value & 4) == 0 and (t & 0x400) == 0) {
                    ch.current_sample_index +%= 1;
                    ch.current_sample_index &= 0x7;
                    ch.sample_surpressed = false;
                } else if (ch.sample_length == 0x7FF and
                    old_sample_length != 0x7FF and
                    ch.sample_surpressed)
                {
                    extra_delay += 2;
                }
            }
            // Timing quirk: if already active, sound starts 2 (2MHz) ticks earlier.
            ch.delay = 4 - a.lf_div + extra_delay;
            ch.sample_countdown = (ch.sample_length ^ 0x7FF) * 2 + ch.delay;
        }
        ch.current_volume = gb.io_registers[nrx2_reg] >> 4;
        if (a.is_active[index]) {
            updateSquareSample(gb, index, 0);
        }

        ch.volume_countdown = gb.io_registers[nrx2_reg] & 7;

        if ((gb.io_registers[nrx2_reg] & 0xF8) != 0 and !a.is_active[index]) {
            a.is_active[index] = true;
            updateSample(gb, index, 0, 0);
            ch.sample_surpressed = !force_unsurpressed;
        }
        if (ch.pulse_length == 0) {
            ch.pulse_length = 0x40;
            ch.length_enabled = false;
        }

        if (index == SQUARE_1) {
            const nr10 = gb.io_registers[gbm.IO_NR10];
            a.square_sweep_instant_calculation_done = false;
            a.shadow_sweep_sample_length = 0;
            a.channel1_completed_addend = 0;
            if ((nr10 & 7) != 0) {
                // APU bug: if shift is nonzero, overflow check also occurs on trigger
                a.square_sweep_calculate_countdown = nr10 & 0x7;
                if ((a.lf_div ^ @intFromBool(!gb.cgb_double_speed)) != 0 and gb.model <= gbm.MODEL_CGB_C) {
                    a.square_sweep_calculate_countdown_reload_timer = 3;
                } else {
                    a.square_sweep_calculate_countdown_reload_timer = 2;
                }
                a.unshifted_sweep = false;
                if (!was_active) {
                    a.square_sweep_calculate_countdown_reload_timer += 1;
                }
                a.sweep_length_addend = a.square_channels[SQUARE_1].sample_length;
                a.sweep_length_addend >>= @intCast(nr10 & 7);
            } else {
                a.sweep_length_addend = 0;
            }
            a.channel_1_restart_hold = 2 - a.lf_div + @as(u8, @intFromBool(gb.isCgb() and gb.model != gbm.MODEL_CGB_D)) * 2;
            a.square_sweep_countdown = ((nr10 >> 4) & 7) ^ 7;
        }
    }

    // APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once.
    if (((value & 0x40) != 0 or (gb.isCgb() and gb.model <= gbm.MODEL_CGB_B)) and
        !ch.length_enabled and
        (a.div_divider & 1) != 0 and
        ch.pulse_length != 0)
    {
        ch.pulse_length -= 1;
        if (ch.pulse_length == 0) {
            if ((value & 0x80) != 0) {
                ch.pulse_length = 0x3F;
            } else {
                a.is_active[index] = false;
                updateSample(gb, index, 0, 0);
            }
        }
    }
    ch.length_enabled = (value & 0x40) != 0;
}

fn writeNr34(gb: *GB, value: u8) void {
    const a = &gb.apu;
    const wave = &a.wave_channel;
    wave.sample_length &= 0xFF;
    wave.sample_length |= @as(u16, value & 7) << 8;
    if ((value & 0x80) != 0) {
        wave.pulsed = true;
        // DMG bug: wave RAM gets corrupted if the channel is retriggerred 1 cycle before the APU
        // reads from it.
        if (!gb.isCgb() and
            a.is_active[WAVE] and
            wave.sample_countdown == 0)
        {
            const offset: u32 = ((@as(u32, wave.current_sample_index) + 1) >> 1) & 0xF;
            const W = gbm.IO_WAV_START;
            if (offset < 4 and gb.model != gbm.MODEL_MGB) {
                gb.io_registers[W] = gb.io_registers[W + offset];
            } else {
                const block = offset & ~@as(u32, 3);
                const x = gb.io_registers[W];
                const y = gb.io_registers[W + block];
                const z = gb.io_registers[W + offset];
                gb.io_registers[W + block] = (x & y) | (x & z) | (y & z);
                var k: u32 = 0;
                while (k < 4) : (k += 1) {
                    gb.io_registers[W + k] = gb.io_registers[W + block + k];
                }
            }
        }
        wave.current_sample_index = 0;
        if (a.is_active[WAVE] and wave.sample_countdown == 0) {
            wave.current_sample_byte = gb.io_registers[gbm.IO_WAV_START];
        }
        if (wave.enable) {
            a.is_active[WAVE] = true;
            updateSample(gb, WAVE, (wave.current_sample_byte >> 4) >> @intCast(wave.shift), 0);
        }
        wave.sample_countdown = (wave.sample_length ^ 0x7FF) + 3;
        if (wave.pulse_length == 0) {
            wave.pulse_length = 0x100;
            wave.length_enabled = false;
        }
    }

    // APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once.
    if (((value & 0x40) != 0 or (gb.isCgb() and gb.model <= gbm.MODEL_CGB_B)) and
        !wave.length_enabled and
        (a.div_divider & 1) != 0 and
        wave.pulse_length != 0)
    {
        wave.pulse_length -= 1;
        if (wave.pulse_length == 0) {
            if ((value & 0x80) != 0) {
                wave.pulse_length = 0xFF;
            } else {
                a.is_active[WAVE] = false;
                updateSample(gb, WAVE, 0, 0);
            }
        }
    }
    wave.length_enabled = (value & 0x40) != 0;
}

pub fn setSampleRate(gb: *GB, sample_rate: u32) void {
    gb.apu_output.sample_rate = sample_rate;
    if (sample_rate != 0) {
        if (constants.lookup(sample_rate, gb.clock_rate)) |c| {
            gb.apu_output.highpass_rate = @bitCast(c.highpass_rate_bits);
            gb.apu_output.max_cycles_per_sample = c.max_cycles_per_sample;
            gb.apu_output.quick_fraction_multiply_cache = c.quick_fraction_multiply_cache;
            return;
        }
        // Not in the precomputed table: compute as GB_set_sample_rate does.
        // (pow() may differ by an ulp from the C library's result.)
        const clock: f64 = @floatFromInt(gb.clock_rate);
        const rate: f64 = @floatFromInt(sample_rate);
        gb.apu_output.highpass_rate = std.math.pow(f64, 0.999958, clock / rate);
        gb.apu_output.max_cycles_per_sample = @intFromFloat(@ceil(clock / 2.0 / rate));
        gb.apu_output.quick_fraction_multiply_cache[0] = @intFromFloat(@round(rate * 2.0 / clock * (1 << 28)));
        var i: u32 = 1;
        while (i < QUICK_MULTIPLY_COUNT) : (i += 1) {
            gb.apu_output.quick_fraction_multiply_cache[i] = gb.apu_output.quick_fraction_multiply_cache[0] *% (i + 1);
        }
    } else {
        gb.apu_output.max_cycles_per_sample = 0x400;
    }
}

pub fn setSampleCallback(gb: *GB, callback: ?gbm.SampleCallback) void {
    gb.apu_output.sample_callback = callback;
}

pub fn setHighpassFilterMode(gb: *GB, mode: u8) void {
    gb.apu_output.highpass_mode = mode;
}
