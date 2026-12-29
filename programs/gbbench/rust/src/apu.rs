//! Audio processing unit (apu.c): channels, frame sequencer, register
//! behaviour and band-limited sample rendering. Recording, VGM, interference
//! and the channel muting API are not part of the port.

use crate::apu_constants::{lookup_rate_constants, BAND_LIMITED_STEPS};
use crate::gb::*;

pub const BAND_LIMITED_WIDTH: usize = 64;
pub const BAND_LIMITED_PHASES: u32 = 256;
const BAND_LIMITED_BUFFER: usize = BAND_LIMITED_WIDTH * 2;
pub const QUICK_MULTIPLY_COUNT: usize = 64;
const BAND_LIMITED_ONE: u32 = 0x10000;

const DAC_DECAY_SPEED: u32 = 20000;
const DAC_ATTACK_SPEED: u32 = 20000;

const MAX_CH_AMP: u32 = 0xFF0;
const CH_STEP: u32 = MAX_CH_AMP / 0xF / 8;

const SQUARE_1: usize = 0;
const SQUARE_2: usize = 1;
const WAVE: usize = 2;
const NOISE: usize = 3;
const N_CHANNELS: usize = 4;

const SKIP_DIV_EVENT_INACTIVE: u8 = 0;
const SKIP_DIV_EVENT_SKIPPED: u8 = 1;
const SKIP_DIV_EVENT_SKIP: u8 = 2;

pub const HIGHPASS_OFF: u8 = 0;
pub const HIGHPASS_ACCURATE: u8 = 1;

const DUTIES: [u8; 32] = [
    0, 0, 0, 0, 0, 0, 0, 1, //
    1, 0, 0, 0, 0, 0, 0, 1, //
    1, 0, 0, 0, 0, 1, 1, 1, //
    0, 1, 1, 1, 1, 1, 1, 0,
];

#[derive(Clone, Copy, Default)]
pub struct EnvelopeClock {
    pub locked: bool,
    pub clock: bool,
    pub should_lock: bool,
}

#[derive(Clone, Copy, Default)]
pub struct SquareChannel {
    pub pulse_length: u16,
    pub current_volume: u8,
    pub volume_countdown: u8,
    pub current_sample_index: u8,
    pub sample_surpressed: bool,
    pub sample_countdown: u16,
    pub sample_length: u16,
    pub length_enabled: bool,
    pub envelope_clock: EnvelopeClock,
    pub delay: u8,
    pub did_tick: bool,
    pub just_reloaded: bool,
}

#[derive(Clone, Copy, Default)]
pub struct WaveChannel {
    pub enable: bool,
    pub pulse_length: u16,
    pub shift: u8,
    pub sample_length: u16,
    pub length_enabled: bool,
    pub sample_countdown: u16,
    pub current_sample_index: u8,
    pub current_sample_byte: u8,
    pub wave_form_just_read: bool,
    pub pulsed: bool,
    pub bugged_read_countdown: u8,
}

#[derive(Clone, Copy, Default)]
pub struct NoiseChannel {
    pub pulse_length: u16,
    pub current_volume: u8,
    pub volume_countdown: u8,
    pub lfsr: u16,
    pub narrow: bool,
    pub counter_countdown: u8,
    pub counter: u16,
    pub length_enabled: bool,
    pub alignment: u8,
    pub current_lfsr_sample: bool,
    pub did_step_counter: bool,
    pub countdown_reloaded: bool,
    pub dmg_delayed_start: u8,
    pub envelope_clock: EnvelopeClock,
}

/// GB_apu_t
#[derive(Clone, Copy, Default)]
pub struct Apu {
    pub global_enable: bool,
    pub apu_cycles: u16,
    pub samples: [u8; N_CHANNELS],
    pub is_active: [bool; N_CHANNELS],
    pub div_divider: u8,
    pub lf_div: u8,
    pub square_sweep_countdown: u8,
    pub square_sweep_calculate_countdown: u8,
    pub square_sweep_calculate_countdown_reload_timer: u8,
    pub sweep_length_addend: u16,
    pub shadow_sweep_sample_length: u16,
    pub unshifted_sweep: bool,
    pub square_sweep_instant_calculation_done: bool,
    pub channel_1_restart_hold: u8,
    pub channel1_completed_addend: u16,
    pub square_channels: [SquareChannel; 2],
    pub wave_channel: WaveChannel,
    pub noise_channel: NoiseChannel,
    pub skip_div_event: u8,
    pub pcm_mask: [u8; 2],
    pub apu_cycles_in_2mhz: bool,
    pub pending_envelope_tick: bool,
    pub noise_counter_active: bool,
    pub noise_background_counter_active: bool,
    pub lfsr_stepped_in_narrow: bool,
    pub lfsr_bit_7_before_step: bool,
    pub noise_started_with_dac_disabled: bool,
    pub noise_feedback_latch: bool,
    pub square_clock_active: [bool; 2],
    pub square_duty_output: [bool; 2],
}

#[derive(Clone, Copy, Default, PartialEq, Eq)]
pub struct Sample {
    pub left: i16,
    pub right: i16,
}

#[derive(Clone, Copy, Default)]
struct Sample32 {
    left: i32,
    right: i32,
}

/// GB_band_limited_t
#[derive(Clone, Copy)]
pub struct BandLimited {
    buffer: [Sample32; BAND_LIMITED_BUFFER],
    output: Sample32,
    pos: u8,
    input: Sample,
    last_output: Sample,
    silence_detection: u32,
}

impl BandLimited {
    fn new() -> BandLimited {
        BandLimited {
            buffer: [Sample32::default(); BAND_LIMITED_BUFFER],
            output: Sample32::default(),
            pos: 0,
            input: Sample::default(),
            last_output: Sample::default(),
            silence_detection: 0,
        }
    }

    fn update(&mut self, input: Sample, phase: u32) {
        if input == self.input {
            return;
        }
        let delay = (phase / BAND_LIMITED_PHASES) as usize;
        let phase = (phase & (BAND_LIMITED_PHASES - 1)) as usize;
        let delta_left = input.left as i32 - self.input.left as i32;
        let delta_right = input.right as i32 - self.input.right as i32;
        self.input = input;
        let steps = &BAND_LIMITED_STEPS[phase];
        for i in 0..BAND_LIMITED_WIDTH {
            let offset = (i + self.pos as usize + delay) & (BAND_LIMITED_BUFFER - 1);
            let b = &mut self.buffer[offset];
            b.left = b.left.wrapping_add(delta_left.wrapping_mul(steps[i]));
            b.right = b.right.wrapping_add(delta_right.wrapping_mul(steps[i]));
        }
    }

    fn update_unfiltered(&mut self, input: Sample, delay: u32) {
        if input == self.input {
            return;
        }
        let delta_left = input.left as i32 - self.input.left as i32;
        let delta_right = input.right as i32 - self.input.right as i32;
        self.input = input;
        let offset = ((self.pos as u32).wrapping_add(delay) as usize) & (BAND_LIMITED_BUFFER - 1);
        let b = &mut self.buffer[offset];
        b.left = b.left.wrapping_add(delta_left.wrapping_mul(BAND_LIMITED_ONE as i32));
        b.right = b.right.wrapping_add(delta_right.wrapping_mul(BAND_LIMITED_ONE as i32));
    }

    fn read(&mut self, multiplier: u32) -> Sample {
        let pos = self.pos as usize;
        self.output.left = self.output.left.wrapping_add(self.buffer[pos].left);
        self.output.right = self.output.right.wrapping_add(self.buffer[pos].right);
        self.buffer[pos] = Sample32::default();
        self.pos = ((pos + 1) & (BAND_LIMITED_BUFFER - 1)) as u8;

        /* int32 * uint32 is computed in uint32 */
        let mut output = Sample {
            left: ((self.output.left as u32).wrapping_mul(multiplier) / BAND_LIMITED_ONE) as i16,
            right: ((self.output.right as u32).wrapping_mul(multiplier) / BAND_LIMITED_ONE) as i16,
        };

        let diff = (output.left as i32 - self.last_output.left as i32).unsigned_abs();
        if diff > 4 {
            self.silence_detection = 0;
            self.last_output = output;
            return output;
        }
        let diff = (output.right as i32 - self.last_output.right as i32).unsigned_abs();
        if diff > 4 {
            self.silence_detection = 0;
            self.last_output = output;
            return output;
        }
        if self.silence_detection == 4000 {
            output = self.last_output;
        } else {
            self.silence_detection += 1;
        }
        output
    }
}

#[derive(Clone, Copy, Default)]
struct DacDelay {
    multiplier: [u8; N_CHANNELS],
    enabled: u8,
}

/// GB_apu_output_t
pub struct ApuOutput {
    pub sample_rate: u32,
    pub sample_cycles: u32,
    pub max_cycles_per_sample: u32,
    pub cycles_since_render: u32,
    pub sample_fraction: u32,
    pub quick_fraction_multiply_cache: [u32; QUICK_MULTIPLY_COUNT],
    band_limited: [BandLimited; N_CHANNELS],
    dac_discharge: [f64; N_CHANNELS],
    dac_delay: [DacDelay; BAND_LIMITED_WIDTH / 2],
    dac_delay_pos: u8,
    pub edge_triggered: [bool; N_CHANNELS],
    pub highpass_mode: u8,
    pub highpass_rate: f64,
    highpass_diff_left: f64,
    highpass_diff_right: f64,
    pub square_sweep_disable_stepping: bool,
}

impl ApuOutput {
    pub fn new() -> ApuOutput {
        ApuOutput {
            sample_rate: 0,
            sample_cycles: 0,
            max_cycles_per_sample: 0,
            cycles_since_render: 0,
            sample_fraction: 0,
            quick_fraction_multiply_cache: [0; QUICK_MULTIPLY_COUNT],
            band_limited: [BandLimited::new(); N_CHANNELS],
            dac_discharge: [0.0; N_CHANNELS],
            dac_delay: [DacDelay::default(); BAND_LIMITED_WIDTH / 2],
            dac_delay_pos: 0,
            edge_triggered: [false; N_CHANNELS],
            highpass_mode: HIGHPASS_OFF,
            highpass_rate: 0.0,
            highpass_diff_left: 0.0,
            highpass_diff_right: 0.0,
            square_sweep_disable_stepping: false,
        }
    }

    #[inline]
    fn sample_fraction_multiply(&self, multiplier: u32) -> u32 {
        if multiplier == 0 {
            return 0;
        }
        if multiplier < QUICK_MULTIPLY_COUNT as u32 + 1 {
            return self.quick_fraction_multiply_cache[(multiplier - 1) as usize];
        }
        self.quick_fraction_multiply_cache[0].wrapping_mul(multiplier)
    }
}

#[inline]
fn smooth(x: f64) -> f64 {
    3.0 * x * x - 2.0 * x * x * x
}

#[inline]
fn set_envelope_clock(clock: &mut EnvelopeClock, value: bool, direction: bool, volume: u8) {
    if clock.clock == value {
        return;
    }
    if value {
        clock.clock = true;
        clock.should_lock = (volume == 0xF && direction) || (volume == 0x0 && !direction);
    } else {
        clock.clock = false;
        clock.locked |= clock.should_lock;
    }
}

fn nrx2_glitch_inner(volume: &mut u8, value: u8, old_value: u8, countdown: &mut u8, lock: &mut EnvelopeClock) {
    if lock.clock {
        *countdown = value & 7;
    }
    let mut should_tick = (value & 7) != 0 && (old_value & 7) == 0 && !lock.locked;
    let should_invert = ((value & 8) ^ (old_value & 8)) != 0;

    if (value & 0xF) == 8 && (old_value & 0xF) == 8 && !lock.locked {
        should_tick = true;
    }

    if should_invert {
        if (value & 8) != 0 {
            if (old_value & 7) == 0 && !lock.locked {
                *volume ^= 0xF;
            } else {
                *volume = 0xEu8.wrapping_sub(*volume);
                *volume &= 0xF;
            }
            should_tick = false;
        } else {
            *volume = 0x10u8.wrapping_sub(*volume);
            *volume &= 0xF;
        }
    }
    if should_tick {
        if (value & 8) != 0 {
            *volume = volume.wrapping_add(1);
        } else {
            *volume = volume.wrapping_sub(1);
        }
        *volume &= 0xF;
    } else if (value & 7) == 0 && lock.clock {
        set_envelope_clock(lock, false, false, 0);
    }
}

fn nrx2_glitch(model: u32, volume: &mut u8, value: u8, old_value: u8, countdown: &mut u8, lock: &mut EnvelopeClock) {
    if model <= MODEL_CGB_C {
        nrx2_glitch_inner(volume, 0xFF, old_value, countdown, lock);
        nrx2_glitch_inner(volume, value, 0xFF, countdown, lock);
    } else {
        nrx2_glitch_inner(volume, value, old_value, countdown, lock);
    }
}

const fn make_cgb_e_category2_glitch_map() -> [u8; 64] {
    let mut m = [0u8; 64];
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
    m
}

static CATEGORY2_GLITCH_MAP: [u8; 64] = make_cgb_e_category2_glitch_map();

const READ_MASK: [u8; IO_WAV_END - IO_NR10 + 1] = [
    /* NRX0  NRX1  NRX2  NRX3  NRX4 */
    0x80, 0x3F, 0x00, 0xFF, 0xBF, // NR1X
    0xFF, 0x3F, 0x00, 0xFF, 0xBF, // NR2X
    0x7F, 0xFF, 0x9F, 0xFF, 0xBF, // NR3X
    0xFF, 0xFF, 0x00, 0x00, 0xBF, // NR4X
    0x00, 0x00, 0x70, 0xFF, 0xFF, // NR5X
    0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, // Unused
    // Wave RAM
    0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0, 0,
];

impl Gb {
    /// GB_apu_is_DAC_enabled
    #[inline]
    fn apu_is_dac_enabled(&self, index: usize) -> bool {
        match index {
            SQUARE_1 => (self.s.io[IO_NR12] & 0xF8) != 0,
            SQUARE_2 => (self.s.io[IO_NR22] & 0xF8) != 0,
            WAVE => self.s.apu.wave_channel.enable,
            _ => (self.s.io[IO_NR42] & 0xF8) != 0,
        }
    }

    fn update_sample_internal(&mut self, index: usize, mut value: i8, cycles_offset: u32, force_update: bool) {
        /* Models above CGB-E (AGB) are not supported. */
        if !force_update && value == 0 && self.s.apu.samples[index] == 0 {
            return;
        }

        if !self.apu_is_dac_enabled(index) {
            value = self.s.apu.samples[index] as i8;
        } else {
            self.s.apu.samples[index] = value as u8;
        }

        if self.apu_output.sample_rate != 0 {
            let mut right_volume: u32 = 0;
            if (self.s.io[IO_NR51] & (1 << index)) != 0 {
                right_volume = (self.s.io[IO_NR50] & 7) as u32 + 1;
            }
            let mut left_volume: u32 = 0;
            if (self.s.io[IO_NR51] & (0x10 << index)) != 0 {
                left_volume = ((self.s.io[IO_NR50] >> 4) & 7) as u32 + 1;
            }
            let base = (0xF - value as i32 * 2) as u32;
            let output = Sample {
                left: base.wrapping_mul(left_volume) as i16,
                right: base.wrapping_mul(right_volume) as i16,
            };
            if self.apu_output.max_cycles_per_sample == 1 {
                self.apu_output.band_limited[index].update_unfiltered(output, cycles_offset);
            } else {
                let phase = ((self
                    .apu_output
                    .sample_fraction
                    .wrapping_add(self.apu_output.sample_fraction_multiply(cycles_offset))
                    >> 8)
                    .wrapping_mul(BAND_LIMITED_PHASES))
                    >> 20;
                self.apu_output.band_limited[index].update(output, phase);
            }
        }
    }

    #[inline]
    fn update_sample(&mut self, index: usize, value: i8, cycles_offset: u32) {
        self.update_sample_internal(index, value, cycles_offset, false);
    }

    fn render(&mut self) {
        let mut output = Sample::default();
        let mut enabled_dacs: u8 = 0;
        let delay_dac = !self.is_cgb && self.apu_output.max_cycles_per_sample != 1;

        for i in 0..N_CHANNELS {
            let mut multiplier: f64 = CH_STEP as f64;

            /* model <= CGB_E */
            if !self.apu_is_dac_enabled(i) {
                self.apu_output.dac_discharge[i] -= DAC_DECAY_SPEED as f64 / self.apu_output.sample_rate as f64;
                if self.apu_output.dac_discharge[i] < 0.0 {
                    multiplier = 0.0;
                    self.apu_output.dac_discharge[i] = 0.0;
                } else {
                    multiplier *= smooth(self.apu_output.dac_discharge[i]);
                }
            } else {
                self.apu_output.dac_discharge[i] += DAC_ATTACK_SPEED as f64 / self.apu_output.sample_rate as f64;
                if self.apu_output.dac_discharge[i] > 1.0 {
                    self.apu_output.dac_discharge[i] = 1.0;
                } else {
                    multiplier *= smooth(self.apu_output.dac_discharge[i]);
                }
            }

            enabled_dacs |= (self.apu_is_dac_enabled(i) as u8) << i;

            if delay_dac {
                let pos = self.apu_output.dac_delay_pos as usize;
                let delayed = self.apu_output.dac_delay[pos].multiplier[i];
                self.apu_output.dac_delay[pos].multiplier[i] = multiplier as u8;
                multiplier = delayed as f64;
            }
            let channel_output = self.apu_output.band_limited[i].read(multiplier as u32);

            output.left = output.left.wrapping_add(channel_output.left);
            output.right = output.right.wrapping_add(channel_output.right);
        }
        if delay_dac {
            let pos = self.apu_output.dac_delay_pos as usize;
            let delayed = self.apu_output.dac_delay[pos].enabled;
            self.apu_output.dac_delay[pos].enabled = enabled_dacs;
            enabled_dacs = delayed;
            self.apu_output.dac_delay_pos = ((pos + 1) % (BAND_LIMITED_WIDTH / 2)) as u8;
        }
        self.apu_output.cycles_since_render = 0;
        if self.apu_output.sample_fraction < (1 << 28) {
            self.apu_output.sample_fraction = 0;
        } else {
            self.apu_output.sample_fraction -= 1 << 28;
        }

        let mut filtered_output = Sample::default();
        if self.is_cgb || enabled_dacs != 0 {
            filtered_output = if self.apu_output.highpass_mode != HIGHPASS_OFF {
                Sample {
                    left: (output.left as i32 - (self.apu_output.highpass_diff_left as i32 as i16) as i32) as i16,
                    right: (output.right as i32 - (self.apu_output.highpass_diff_right as i32 as i16) as i32) as i16,
                }
            } else {
                output
            };

            match self.apu_output.highpass_mode {
                HIGHPASS_OFF => {
                    self.apu_output.highpass_diff_left = 0.0;
                    self.apu_output.highpass_diff_right = 0.0;
                }
                HIGHPASS_ACCURATE => {
                    let rate = self.apu_output.highpass_rate;
                    let l = output.left as f64 - (output.left as f64 - self.apu_output.highpass_diff_left) * rate;
                    let r = output.right as f64 - (output.right as f64 - self.apu_output.highpass_diff_right) * rate;
                    self.apu_output.highpass_diff_left = l;
                    self.apu_output.highpass_diff_right = r;
                }
                _ => {}
            }
        }

        self.on_sample(filtered_output.left, filtered_output.right);
    }

    fn update_square_sample(&mut self, index: usize, cycles: u32) {
        if self.s.apu.square_channels[index].sample_surpressed {
            return;
        }

        let duty = self.s.io[if index == SQUARE_1 { IO_NR11 } else { IO_NR21 }] >> 6;
        let output = if !self.is_cgb {
            self.s.apu.square_duty_output[index]
        } else {
            DUTIES[(self.s.apu.square_channels[index].current_sample_index + duty * 8) as usize] != 0
        };
        let v = if output { self.s.apu.square_channels[index].current_volume as i8 } else { 0 };
        self.update_sample(index, v, cycles);
    }

    #[inline]
    fn update_wave_sample(&mut self, cycles: u32) {
        let w = &self.s.apu.wave_channel;
        let v = if (w.current_sample_index & 1) != 0 {
            (w.current_sample_byte & 0xF) >> w.shift
        } else {
            (w.current_sample_byte >> 4) >> w.shift
        };
        self.update_sample(WAVE, v as i8, cycles);
    }

    fn tick_square_envelope(&mut self, index: usize) {
        set_envelope_clock(&mut self.s.apu.square_channels[index].envelope_clock, false, false, 0);
        if self.s.apu.square_channels[index].envelope_clock.locked {
            return;
        }
        let nrx2 = self.s.io[if index == SQUARE_1 { IO_NR12 } else { IO_NR22 }];

        if (nrx2 & 7) == 0 {
            return;
        }
        if self.s.cgb_double_speed {
            if index == SQUARE_1 {
                self.s.apu.pcm_mask[0] &= self.s.apu.square_channels[SQUARE_1].current_volume | 0xF1;
            } else {
                let mask: u8 = 0x3F;
                self.s.apu.pcm_mask[0] &= (self.s.apu.square_channels[SQUARE_2].current_volume << 4) | mask;
            }
        }

        set_envelope_clock(&mut self.s.apu.square_channels[index].envelope_clock, false, false, 0);

        let ch = &mut self.s.apu.square_channels[index];
        if (nrx2 & 8) != 0 {
            ch.current_volume = ch.current_volume.wrapping_add(1);
        } else {
            ch.current_volume = ch.current_volume.wrapping_sub(1);
        }

        if self.s.apu.is_active[index] {
            self.update_square_sample(index, 0);
        }
    }

    fn tick_noise_envelope(&mut self) {
        set_envelope_clock(&mut self.s.apu.noise_channel.envelope_clock, false, false, 0);
        if self.s.apu.noise_channel.envelope_clock.locked {
            return;
        }

        let nr42 = self.s.io[IO_NR42];
        if (nr42 & 7) == 0 {
            return;
        }

        if self.s.cgb_double_speed {
            self.s.apu.pcm_mask[1] &= (self.s.apu.noise_channel.current_volume << 4) | 0x1F;
        }

        let ch = &mut self.s.apu.noise_channel;
        if (nr42 & 8) != 0 {
            ch.current_volume = ch.current_volume.wrapping_add(1);
        } else {
            ch.current_volume = ch.current_volume.wrapping_sub(1);
        }

        if self.s.apu.is_active[NOISE] {
            let n = &self.s.apu.noise_channel;
            let v = if (n.lfsr & 1) != 0 { n.current_volume as i8 } else { 0 };
            self.update_sample(NOISE, v, 0);
        }
    }

    fn sweep_calculation_done(&mut self, cycles: u32) {
        /* APU bug: sweep frequency is checked after adding the sweep delta twice */
        if self.s.apu.channel_1_restart_hold == 0 {
            self.s.apu.shadow_sweep_sample_length = self.s.apu.square_channels[SQUARE_1].sample_length;
        }
        if (self.s.io[IO_NR10] & 8) != 0 {
            self.s.apu.sweep_length_addend ^= 0x7FF;
        }
        if self.s.apu.shadow_sweep_sample_length as u32 + self.s.apu.sweep_length_addend as u32 > 0x7FF
            && (self.s.io[IO_NR10] & 8) == 0
        {
            self.s.apu.is_active[SQUARE_1] = false;
            let offset = (self.s.apu.square_sweep_calculate_countdown as u32 * 2).wrapping_sub(cycles);
            self.update_sample(SQUARE_1, 0, offset);
        }
        self.s.apu.channel1_completed_addend = self.s.apu.sweep_length_addend;
    }

    fn trigger_sweep_calculation(&mut self) {
        let nr10 = self.s.io[IO_NR10];
        if (nr10 & 0x70) != 0 && self.s.apu.square_sweep_countdown == 7 {
            let apu = &mut self.s.apu;
            if (nr10 & 0x07) != 0 {
                apu.square_channels[SQUARE_1].sample_length = apu
                    .sweep_length_addend
                    .wrapping_add(apu.shadow_sweep_sample_length)
                    .wrapping_add(((nr10 & 0x8) != 0) as u16);
                apu.square_channels[SQUARE_1].sample_length &= 0x7FF;
            }
            if apu.channel_1_restart_hold == 0 {
                apu.sweep_length_addend = apu.square_channels[SQUARE_1].sample_length;
                apu.sweep_length_addend >>= nr10 & 7;
            }

            /* Recalculation and overflow check only occurs after a delay */
            apu.square_sweep_calculate_countdown = nr10 & 0x7;
            apu.square_sweep_calculate_countdown_reload_timer = 1u8.wrapping_add(apu.lf_div);
            if !self.s.cgb_double_speed && self.during_div_write {
                apu.square_sweep_calculate_countdown_reload_timer = 1;
            }
            apu.unshifted_sweep = (nr10 & 0x7) == 0;
            apu.square_sweep_countdown = ((nr10 >> 4) & 7) ^ 7;
            if apu.square_sweep_calculate_countdown == 0 {
                apu.square_sweep_instant_calculation_done = true;
            }
        }
    }

    /// GB_apu_delayed_envelope_tick
    pub fn apu_delayed_envelope_tick(&mut self) {
        self.s.apu.pending_envelope_tick = false;
        if !self.s.apu.global_enable {
            return;
        }

        self.apu_run(true);
        self.s.apu.pcm_mask = [0xFF, 0xFF];

        for i in SQUARE_1..=SQUARE_2 {
            if self.s.apu.square_channels[i].envelope_clock.clock {
                self.tick_square_envelope(i);
            }
        }

        if self.s.apu.noise_channel.envelope_clock.clock {
            self.tick_noise_envelope();
        }
    }

    /// GB_apu_div_event
    pub fn apu_div_event(&mut self) {
        self.apu_run(true);
        self.s.apu.pcm_mask = [0xFF, 0xFF];

        if !self.s.apu.global_enable {
            return;
        }
        if self.s.apu.skip_div_event == SKIP_DIV_EVENT_SKIP {
            self.s.apu.skip_div_event = SKIP_DIV_EVENT_SKIPPED;
            return;
        }
        if self.s.apu.skip_div_event == SKIP_DIV_EVENT_SKIPPED {
            self.s.apu.skip_div_event = SKIP_DIV_EVENT_INACTIVE;
        } else {
            self.s.apu.div_divider = self.s.apu.div_divider.wrapping_add(1);
        }

        if (self.s.apu.div_divider & 7) == 7 {
            for i in SQUARE_1..=SQUARE_2 {
                let ch = &mut self.s.apu.square_channels[i];
                if !ch.envelope_clock.clock {
                    ch.volume_countdown = ch.volume_countdown.wrapping_sub(1);
                    ch.volume_countdown &= 7;
                }
            }
            let n = &mut self.s.apu.noise_channel;
            if !n.envelope_clock.clock {
                n.volume_countdown = n.volume_countdown.wrapping_sub(1);
                n.volume_countdown &= 7;
            }
        }

        if self.s.cgb_double_speed && (self.s.model == MODEL_CGB_D || self.s.model == MODEL_CGB_E) {
            self.s.apu.pending_envelope_tick = true;
        } else {
            for i in SQUARE_1..=SQUARE_2 {
                if self.s.apu.square_channels[i].envelope_clock.clock {
                    self.tick_square_envelope(i);
                }
            }

            if self.s.apu.noise_channel.envelope_clock.clock {
                self.tick_noise_envelope();
            }
        }

        if (self.s.apu.div_divider & 1) == 1 {
            for i in SQUARE_1..=SQUARE_2 {
                let ch = &mut self.s.apu.square_channels[i];
                if ch.length_enabled && ch.pulse_length != 0 {
                    ch.pulse_length -= 1;
                    if ch.pulse_length == 0 {
                        self.s.apu.is_active[i] = false;
                        self.update_sample(i, 0, 0);
                    }
                }
            }

            let w = &mut self.s.apu.wave_channel;
            if w.length_enabled && w.pulse_length != 0 {
                w.pulse_length -= 1;
                if w.pulse_length == 0 {
                    /* model > CGB_E branch not supported */
                    self.s.apu.is_active[WAVE] = false;
                    self.update_sample(WAVE, 0, 0);
                }
            }

            let n = &mut self.s.apu.noise_channel;
            if n.length_enabled && n.pulse_length != 0 {
                n.pulse_length -= 1;
                if n.pulse_length == 0 {
                    self.s.apu.is_active[NOISE] = false;
                    self.update_sample(NOISE, 0, 0);
                }
            }
        }

        if (self.s.apu.div_divider & 3) == 3 {
            self.s.apu.square_sweep_countdown = self.s.apu.square_sweep_countdown.wrapping_add(1);
            self.s.apu.square_sweep_countdown &= 7;
            self.trigger_sweep_calculation();
        }
    }

    /// GB_apu_div_secondary_event
    pub fn apu_div_secondary_event(&mut self) {
        self.apu_run(true);
        self.s.apu.pcm_mask = [0xFF, 0xFF];

        if !self.s.apu.global_enable {
            return;
        }
        for i in SQUARE_1..=SQUARE_2 {
            let nrx2 = self.s.io[if i == SQUARE_1 { IO_NR12 } else { IO_NR22 }];
            if self.s.apu.is_active[i] && self.s.apu.square_channels[i].volume_countdown == 0 {
                let ch = &mut self.s.apu.square_channels[i];
                ch.volume_countdown = nrx2 & 7;
                let value = ch.volume_countdown != 0;
                let volume = ch.current_volume;
                set_envelope_clock(&mut ch.envelope_clock, value, (nrx2 & 8) != 0, volume);
            }
        }

        if self.s.apu.is_active[NOISE] && self.s.apu.noise_channel.volume_countdown == 0 {
            let nr42 = self.s.io[IO_NR42];
            let n = &mut self.s.apu.noise_channel;
            n.volume_countdown = nr42 & 7;
            let value = n.volume_countdown != 0;
            let volume = n.current_volume;
            set_envelope_clock(&mut n.envelope_clock, value, (nr42 & 8) != 0, volume);
        }
    }

    fn update_lfsr(&mut self, cycles_offset: u32) {
        self.s.apu.noise_channel.current_lfsr_sample = (self.s.apu.noise_channel.lfsr & 1) != 0;
        if self.s.apu.is_active[NOISE] {
            let n = &self.s.apu.noise_channel;
            let v = if n.current_lfsr_sample { n.current_volume as i8 } else { 0 };
            self.update_sample(NOISE, v, cycles_offset);
        }
    }

    #[inline]
    fn lfsr_feedback(&self) -> bool {
        let lfsr = self.s.apu.noise_channel.lfsr;
        ((lfsr ^ (lfsr >> 1) ^ 1) & 1) != 0
    }

    fn shift_lfsr_with_feedback(&mut self, cycles_offset: u32, new_high_bit: bool) {
        self.s.apu.lfsr_bit_7_before_step = (self.s.apu.noise_channel.lfsr & 0x80) != 0;
        let high_bit_mask: u16 = if self.s.apu.noise_channel.narrow { 0x4040 } else { 0x4000 };
        self.s.apu.noise_channel.lfsr >>= 1;

        if new_high_bit {
            self.s.apu.noise_channel.lfsr |= high_bit_mask;
        } else {
            self.s.apu.noise_channel.lfsr &= !high_bit_mask;
        }

        self.update_lfsr(cycles_offset);
        self.s.apu.lfsr_stepped_in_narrow = self.s.apu.noise_channel.narrow;
    }

    fn step_lfsr(&mut self, cycles_offset: u32) {
        let fb = self.lfsr_feedback();
        self.shift_lfsr_with_feedback(cycles_offset, fb);
    }

    fn clock_lfsr(&mut self, cycles_offset: u32) {
        let fb = if !self.is_cgb { self.s.apu.noise_feedback_latch } else { self.lfsr_feedback() };
        self.shift_lfsr_with_feedback(cycles_offset, fb);
    }

    fn read_wave_sample_bus(&self) -> u8 {
        if !self.is_cgb
            && !self.s.apu.is_active[WAVE]
            && self.s.apu.wave_channel.enable
            && self.s.apu.wave_channel.pulsed
        {
            return 0xFF;
        }
        self.s.io[IO_WAV_START + (self.s.address_bus & 0xF) as usize]
    }

    /// GB_apu_run
    pub fn apu_run(&mut self, mut force: bool) {
        let clock_rate = self.clock_rate;
        let orig_force = force;

        'restart: loop {
            let mut cycles: u16 = self.s.apu.apu_cycles;

            if force
                || (cycles as u32).wrapping_add(self.apu_output.cycles_since_render) >= self.apu_output.max_cycles_per_sample
                || self.apu_output.sample_cycles >= clock_rate
                || (self.s.apu.square_sweep_calculate_countdown != 0
                    || self.s.apu.channel_1_restart_hold != 0
                    || self.s.apu.square_sweep_calculate_countdown_reload_timer != 0)
                || (self.s.apu.wave_channel.bugged_read_countdown != 0
                    || (self.s.apu.wave_channel.enable && self.s.apu.wave_channel.pulsed))
            {
                force = true;
            }
            if !force {
                return;
            }

            /* Force renders to never be more than max_cycles_per_sample apart by spliting runs. */
            while (cycles as u32).wrapping_add(self.apu_output.cycles_since_render) > self.apu_output.max_cycles_per_sample {
                if self.apu_output.cycles_since_render > self.apu_output.max_cycles_per_sample {
                    break;
                }

                self.s.apu.apu_cycles =
                    self.apu_output.max_cycles_per_sample.wrapping_sub(self.apu_output.cycles_since_render) as u16;

                if self.s.apu.apu_cycles != 0 {
                    cycles = cycles.wrapping_sub(self.s.apu.apu_cycles);
                    self.apu_run(true);
                    if !orig_force {
                        force = false;
                        self.s.apu.apu_cycles = cycles;
                        continue 'restart;
                    }
                    continue;
                }

                if self.apu_output.sample_cycles >= clock_rate {
                    self.apu_output.sample_cycles -= clock_rate;
                    self.render();
                }
                break;
            }

            self.s.apu.apu_cycles = 0;
            if cycles == 0 {
                /* This can happen in pre-CGB stop mode */
                while self.apu_output.sample_cycles >= clock_rate {
                    self.apu_output.sample_cycles -= clock_rate;
                    self.render();
                }
                return;
            }

            if self.s.apu.wave_channel.bugged_read_countdown != 0 {
                let mut cycles_left = cycles;
                while cycles_left != 0 {
                    cycles_left -= 1;
                    self.s.apu.wave_channel.bugged_read_countdown =
                        self.s.apu.wave_channel.bugged_read_countdown.wrapping_sub(1);
                    if self.s.apu.wave_channel.bugged_read_countdown == 0 {
                        self.s.apu.wave_channel.current_sample_byte = self.read_wave_sample_bus();
                        if self.s.apu.is_active[WAVE] {
                            self.update_wave_sample(0);
                        }
                        break;
                    }
                }
            }

            let mut start_ch4 = false;
            if !self.s.stopped || self.is_cgb {
                if self.s.apu.noise_channel.dmg_delayed_start != 0 {
                    let dds = self.s.apu.noise_channel.dmg_delayed_start;
                    if dds as u16 == cycles {
                        self.s.apu.noise_channel.dmg_delayed_start = 0;
                        start_ch4 = true;
                    } else if dds as u16 > cycles {
                        self.s.apu.noise_channel.dmg_delayed_start = dds.wrapping_sub(cycles as u8);
                    } else {
                        /* Split it into two */
                        cycles -= dds as u16;
                        self.s.apu.apu_cycles = dds as u16;
                        self.apu_run(true);
                    }
                }
                /* To align the square signal to 1MHz */
                self.s.apu.lf_div ^= (cycles & 1) as u8;
                self.s.apu.noise_channel.alignment = self.s.apu.noise_channel.alignment.wrapping_add(cycles as u8);

                let mut sweep_cycles: u32 = cycles as u32 / 2;
                if (cycles & 1) != 0 && self.s.apu.lf_div == 0 {
                    sweep_cycles += 1;
                }

                if self.s.apu.square_sweep_calculate_countdown_reload_timer as u32 > sweep_cycles {
                    self.s.apu.square_sweep_calculate_countdown_reload_timer -= sweep_cycles as u8;
                    sweep_cycles = 0;
                } else {
                    if self.s.apu.square_sweep_calculate_countdown_reload_timer != 0
                        && self.s.apu.square_sweep_calculate_countdown == 0
                        && self.s.apu.square_sweep_instant_calculation_done
                    {
                        self.sweep_calculation_done(cycles as u32);
                    }
                    self.s.apu.square_sweep_instant_calculation_done = false;
                    sweep_cycles -= self.s.apu.square_sweep_calculate_countdown_reload_timer as u32;
                    self.s.apu.square_sweep_calculate_countdown_reload_timer = 0;
                }

                if self.s.apu.square_sweep_calculate_countdown != 0
                    && ((self.s.io[IO_NR10] & 7) != 0 || self.s.apu.unshifted_sweep)
                {
                    if self.s.apu.square_sweep_calculate_countdown as u32 > sweep_cycles {
                        self.s.apu.square_sweep_calculate_countdown -= sweep_cycles as u8;
                    } else {
                        self.s.apu.square_sweep_calculate_countdown = 0;
                        self.sweep_calculation_done(cycles as u32);
                    }
                }

                if self.s.apu.channel_1_restart_hold != 0 {
                    if self.s.apu.channel_1_restart_hold as u16 > cycles {
                        self.s.apu.channel_1_restart_hold -= cycles as u8;
                    } else {
                        self.s.apu.channel_1_restart_hold = 0;
                    }
                }

                for i in SQUARE_1..=SQUARE_2 {
                    if self.s.apu.is_active[i] || (!self.is_cgb && self.s.apu.square_clock_active[i]) {
                        let mut cycles_left: u16 = cycles;
                        {
                            let ch = &mut self.s.apu.square_channels[i];
                            if ch.delay != 0 {
                                if (ch.delay as u16) < cycles_left {
                                    ch.delay = 0;
                                } else {
                                    ch.delay -= cycles_left as u8;
                                }
                            }
                        }
                        while cycles_left > self.s.apu.square_channels[i].sample_countdown {
                            let duty;
                            {
                                let ch = &mut self.s.apu.square_channels[i];
                                cycles_left = cycles_left.wrapping_sub(ch.sample_countdown.wrapping_add(1));
                                ch.sample_countdown = ((ch.sample_length ^ 0x7FF).wrapping_mul(2)).wrapping_add(1);
                                ch.current_sample_index = ch.current_sample_index.wrapping_add(1);
                                ch.current_sample_index &= 0x7;
                                duty = self.s.io[if i == SQUARE_1 { IO_NR11 } else { IO_NR21 }] >> 6;
                                self.s.apu.square_duty_output[i] =
                                    DUTIES[(ch.current_sample_index + duty * 8) as usize] != 0;
                                ch.sample_surpressed = false;
                            }
                            if cycles_left == 0 && self.s.apu.samples[i] == 0 {
                                self.s.apu.pcm_mask[0] &= if i == SQUARE_1 { 0xF0 } else { 0x0F };
                            }
                            self.s.apu.square_channels[i].did_tick = true;
                            if self.s.apu.is_active[i] {
                                self.update_square_sample(i, (cycles - cycles_left) as u32);
                            }

                            let edge_sample_index = [7u8, 7, 5, 1][duty as usize];
                            if self.s.apu.square_channels[i].current_sample_index == edge_sample_index {
                                self.apu_output.edge_triggered[i] = true;
                            }
                        }
                        let ch = &mut self.s.apu.square_channels[i];
                        ch.just_reloaded = cycles_left == 0;
                        if cycles_left != 0 {
                            ch.sample_countdown = ch.sample_countdown.wrapping_sub(cycles_left);
                        }
                    }
                }

                self.s.apu.wave_channel.wave_form_just_read = false;
                if self.s.apu.is_active[WAVE] {
                    let mut cycles_left: u16 = cycles;
                    while cycles_left > self.s.apu.wave_channel.sample_countdown {
                        {
                            let w = &mut self.s.apu.wave_channel;
                            cycles_left = cycles_left.wrapping_sub(w.sample_countdown.wrapping_add(1));
                            w.sample_countdown = w.sample_length ^ 0x7FF;
                            w.current_sample_index = w.current_sample_index.wrapping_add(1);
                            w.current_sample_index &= 0x1F;
                            w.current_sample_byte = self.s.io[IO_WAV_START + (w.current_sample_index >> 1) as usize];
                        }
                        self.update_wave_sample((cycles - cycles_left) as u32);
                        self.s.apu.wave_channel.wave_form_just_read = true;
                        if self.s.apu.wave_channel.current_sample_index == 0 {
                            self.apu_output.edge_triggered[WAVE] = true;
                        }
                    }
                    if cycles_left != 0 {
                        let w = &mut self.s.apu.wave_channel;
                        w.sample_countdown = w.sample_countdown.wrapping_sub(cycles_left);
                        w.wave_form_just_read = false;
                    }
                } else if self.s.apu.wave_channel.enable && self.s.apu.wave_channel.pulsed {
                    let mut cycles_left: u16 = cycles;
                    while cycles_left > self.s.apu.wave_channel.sample_countdown {
                        let w = &mut self.s.apu.wave_channel;
                        cycles_left = cycles_left.wrapping_sub(w.sample_countdown.wrapping_add(1));
                        w.sample_countdown = w.sample_length ^ 0x7FF;
                        if cycles_left != 0 {
                            let b = self.read_wave_sample_bus();
                            self.s.apu.wave_channel.current_sample_byte = b;
                        } else {
                            w.bugged_read_countdown = 1;
                        }
                    }
                    let w = &mut self.s.apu.wave_channel;
                    if cycles_left != 0 {
                        w.sample_countdown = w.sample_countdown.wrapping_sub(cycles_left);
                    }
                    if w.sample_countdown == 0 {
                        w.bugged_read_countdown = 2;
                    }
                }

                if self.s.apu.noise_counter_active || self.s.apu.noise_background_counter_active {
                    let mut cycles_left: u16 = cycles;
                    let mut divisor: u32 = ((self.s.io[IO_NR43] & 0x07) as u32) << 2;
                    if divisor == 0 {
                        divisor = 2;
                    }
                    if self.s.apu.noise_channel.counter_countdown == 0 {
                        self.s.apu.noise_channel.counter_countdown = divisor as u8;
                    }
                    while cycles_left >= self.s.apu.noise_channel.counter_countdown as u16 {
                        cycles_left -= self.s.apu.noise_channel.counter_countdown as u16;
                        self.s.apu.noise_channel.counter_countdown = divisor as u8;
                        let mask: u16 = 1u16 << (self.s.io[IO_NR43] >> 4);
                        let old_bit = (self.s.apu.noise_channel.counter & mask) != 0;
                        self.s.apu.noise_channel.counter = self.s.apu.noise_channel.counter.wrapping_add(1);
                        self.s.apu.noise_channel.counter &= 0x3FFF;
                        self.s.apu.noise_channel.did_step_counter = true;
                        let new_bit = (self.s.apu.noise_channel.counter & mask) != 0;

                        if !self.is_cgb && old_bit && !new_bit && self.s.apu.is_active[NOISE] {
                            self.s.apu.noise_feedback_latch = self.lfsr_feedback();
                        }

                        /* Step LFSR */
                        if new_bit && !old_bit && self.s.apu.is_active[NOISE] {
                            if cycles_left == 0 && self.s.apu.samples[NOISE] == 0 && !self.s.cgb_double_speed {
                                self.s.apu.pcm_mask[1] &= 0x0F;
                            }
                            self.clock_lfsr((cycles - cycles_left) as u32);
                        }
                    }
                    if cycles_left != 0 {
                        if self.s.apu.noise_counter_active || self.s.apu.noise_background_counter_active {
                            let n = &mut self.s.apu.noise_channel;
                            n.counter_countdown = n.counter_countdown.wrapping_sub(cycles_left as u8);
                            n.countdown_reloaded = false;
                        }
                    } else {
                        self.s.apu.noise_channel.countdown_reloaded = true;
                        self.apu_output.edge_triggered[NOISE] = true;
                    }
                }
            }

            if self.apu_output.sample_rate != 0 {
                self.apu_output.cycles_since_render = self.apu_output.cycles_since_render.wrapping_add(cycles as u32);
                let f = self.apu_output.sample_fraction_multiply(cycles as u32);
                self.apu_output.sample_fraction = self.apu_output.sample_fraction.wrapping_add(f);

                if self.apu_output.sample_cycles >= clock_rate {
                    self.apu_output.sample_cycles -= clock_rate;
                    self.render();
                }
            }
            if start_ch4 {
                let v = self.s.io[IO_NR44] | 0x80;
                self.apu_write(IO_NR44 as u8, v);
            }
            return;
        }
    }

    /// GB_apu_init
    pub fn apu_init(&mut self) {
        self.s.apu = Apu::default();
        self.s.apu.apu_cycles_in_2mhz = true;
        self.s.apu.lf_div = 1;
        self.s.apu.wave_channel.shift = 4;
        /* APU glitch: When turning the APU on while DIV's bit 4 (or 5 in double speed mode) is on,
           the first DIV/APU event is skipped. */
        if (self.s.div_counter & if self.s.cgb_double_speed { 0x2000 } else { 0x1000 }) != 0 {
            self.s.apu.skip_div_event = SKIP_DIV_EVENT_SKIP;
            self.s.apu.div_divider = 1;
        }
        self.s.apu.square_channels[SQUARE_1].sample_countdown = 0xFFFF;
        self.s.apu.square_channels[SQUARE_2].sample_countdown = 0xFFFF;
    }

    /// GB_apu_read
    pub fn apu_read(&mut self, mut reg: u8) -> u8 {
        self.apu_run(true);
        if reg as usize == IO_NR52 {
            let mut value: u8 = 0;
            for i in 0..N_CHANNELS {
                value >>= 1;
                if self.s.apu.is_active[i] {
                    value |= 0x8;
                }
            }
            if self.s.apu.global_enable {
                value |= 0x80;
            }
            value |= 0x70;
            return value;
        }

        if (reg as usize) >= IO_WAV_START && (reg as usize) <= IO_WAV_END && self.s.apu.is_active[WAVE] {
            if !self.is_cgb && !self.s.apu.wave_channel.wave_form_just_read {
                return 0xFF;
            }
            reg = IO_WAV_START as u8 + self.s.apu.wave_channel.current_sample_index / 2;
        }

        self.s.io[reg as usize] | READ_MASK[reg as usize - IO_NR10]
    }

    fn nr10_write_glitch(&mut self, value: u8) {
        if self.s.model <= MODEL_CGB_C {
            if self.s.apu.square_sweep_calculate_countdown_reload_timer == 1 && self.s.apu.lf_div == 0 {
                if self.s.cgb_double_speed {
                    const CORRUPTION: [u8; 8] = [7, 7, 5, 7, 3, 3, 5, 7];
                    self.s.apu.square_sweep_calculate_countdown =
                        CORRUPTION[(self.s.apu.square_sweep_calculate_countdown & 7) as usize];
                }
            } else if self.s.apu.square_sweep_calculate_countdown_reload_timer > 1 {
                if self.s.cgb_double_speed {
                    self.s.apu.square_sweep_calculate_countdown = value & 7;
                }
            } else if self.s.apu.square_sweep_calculate_countdown != 0 {
                let mut should_zombie_step = false;
                if (self.s.io[IO_NR10] & 7) == 0 {
                    should_zombie_step = (self.s.apu.lf_div ^ self.s.cgb_double_speed as u8) != 0;
                } else if self.s.cgb_double_speed && self.s.apu.square_sweep_calculate_countdown == 1 {
                    should_zombie_step = true;
                }

                if should_zombie_step {
                    self.s.apu.square_sweep_calculate_countdown -= 1;
                    if self.s.apu.square_sweep_calculate_countdown <= 1 {
                        self.s.apu.square_sweep_calculate_countdown = 0;
                        self.sweep_calculation_done(0);
                    }
                }
            }
        } else {
            if self.s.apu.square_sweep_calculate_countdown_reload_timer == 2 {
                self.s.apu.square_sweep_calculate_countdown = value & 0x7;
                if self.s.apu.square_sweep_calculate_countdown == 0 {
                    self.s.apu.square_sweep_calculate_countdown_reload_timer = 0;
                }
            }
            if (value & 7) != 0
                && (self.s.io[IO_NR10] & 7) == 0
                && self.s.apu.lf_div == 0
                && self.s.apu.square_sweep_calculate_countdown > 1
            {
                self.s.apu.square_sweep_calculate_countdown -= 1;
                if self.s.apu.square_sweep_calculate_countdown == 0 {
                    self.sweep_calculation_done(0);
                }
            }
        }
    }

    fn prepare_noise_start(&mut self) {
        if !self.is_cgb {
            self.s.apu.noise_feedback_latch = false;
        }
        let model = self.s.model;
        let double = self.s.cgb_double_speed;
        let nr43 = self.s.io[IO_NR43];
        let apu = &mut self.s.apu;
        apu.noise_counter_active = (self.s.io[IO_NR42] & 0xF8) != 0;
        let was_started_with_dac_disabled = apu.noise_started_with_dac_disabled;
        apu.noise_started_with_dac_disabled = !apu.noise_counter_active;
        let mut divisor: u32 = (nr43 & 0x07) as u32;
        let was_background_counting = apu.noise_background_counter_active;
        apu.noise_background_counter_active = true;
        let mut instant_step = false;
        let mut div_1_glitch = false;
        let active = apu.is_active[NOISE];
        let counter_active = apu.noise_counter_active;
        let n = &mut apu.noise_channel;

        if divisor > 1 && n.counter_countdown == 1 {
            n.counter = n.counter.wrapping_add(1);
            n.counter &= 0x3FFF;
        } else if divisor > 1 && n.counter_countdown == 2 && active && model <= MODEL_CGB_C && double {
            n.counter = n.counter.wrapping_add(1);
            n.counter &= 0x3FFF;
        } else if n.counter_countdown == 2 && (n.alignment & 3) == 0 && active {
            if divisor == 0 {
                divisor = 8;
            } else if divisor == 1 {
                if !n.did_step_counter {
                    div_1_glitch = true;
                }

                let mask: u16 = 1u16 << (nr43 >> 4);
                let old_bit = (n.counter & mask) != 0;
                n.counter = n.counter.wrapping_add(1);
                n.counter &= 0x3FFF;
                let new_bit = (n.counter & mask) != 0;

                if new_bit && !old_bit {
                    instant_step = true;
                }
            }
        }
        n.counter_countdown = if divisor == 0 { 6 } else { (divisor * 4 + 6) as u8 };
        if (n.alignment & 1) != 0 {
            if divisor == 0 {
                if model <= MODEL_CGB_C {
                    n.counter_countdown = n.counter_countdown.wrapping_add(1);
                } else if was_background_counting {
                    n.counter_countdown = n.counter_countdown.wrapping_sub(1);
                } else {
                    n.counter_countdown = n.counter_countdown.wrapping_add(1);
                }
            } else if (n.alignment & 2) != 0 {
                if divisor == 1 && !active {
                    n.counter_countdown = n.counter_countdown.wrapping_add(1);
                } else {
                    n.counter_countdown = n.counter_countdown.wrapping_sub(3);
                }
            } else {
                n.counter_countdown = n.counter_countdown.wrapping_sub(1);
                if divisor == 1 && active {
                    n.counter_countdown = n.counter_countdown.wrapping_sub(4);
                }
            }
        } else if divisor != 0 {
            if (n.alignment & 2) != 0 {
                if double && model <= MODEL_CGB_C && divisor == 1 {
                    n.counter_countdown = n.counter_countdown.wrapping_add(2);
                } else {
                    n.counter_countdown = n.counter_countdown.wrapping_sub(2);
                }
            } else if divisor > 1 && (!double || model > MODEL_CGB_C) {
                n.counter_countdown = n.counter_countdown.wrapping_sub(4);
            } else if divisor == 1 && active && (nr43 & 0xf0) == 0 {
                n.counter_countdown = n.counter_countdown.wrapping_sub(4);
            }
        } else if double && model <= MODEL_CGB_C {
            n.counter_countdown = n.counter_countdown.wrapping_add(2);
        }

        /* Background counting glitches */
        if divisor > 1 {
            if !counter_active && (n.alignment & 3) == 0 {
                n.counter_countdown = n.counter_countdown.wrapping_add(4);
            }
        } else if was_background_counting && !active && (n.alignment & 3) == 0 {
            if divisor == 0 {
                if was_started_with_dac_disabled {
                    n.counter_countdown = n.counter_countdown.wrapping_add(28);
                }
            } else {
                n.counter_countdown = n.counter_countdown.wrapping_sub(4);
            }
        }

        if divisor == 0 && model <= MODEL_CGB_C && was_background_counting && !active && double {
            n.counter_countdown = n.counter_countdown.wrapping_sub(1);
        }
        if div_1_glitch {
            n.counter_countdown = n.counter_countdown.wrapping_sub(4);
        }

        if divisor == 0 && active && (n.alignment & 3) == 3 {
            n.lfsr = 0x0055;
        } else {
            n.lfsr = 0;
        }
        if instant_step {
            self.step_lfsr(0);
        }
    }

    fn nr43_write(&mut self, new: u8) {
        let old_narrow = self.s.apu.noise_channel.narrow;
        self.s.apu.noise_channel.narrow = (new & 8) != 0;
        let old = self.s.io[IO_NR43];
        self.s.io[IO_NR43] = new;

        if (old & 0xF0) == (new & 0xF0) {
            return;
        }

        let mut effective_counter: u16 = self.s.apu.noise_channel.counter;
        if self.s.model <= MODEL_CGB_C && self.s.apu.noise_channel.countdown_reloaded {
            effective_counter |= effective_counter.wrapping_sub(1) & 0x3FFF;
        }
        let old_bit = ((effective_counter >> (old >> 4)) & 1) != 0;

        let glitch_value: u8 = (old & 0x7F) | (new & 0x80);
        let glitch_bit = ((effective_counter >> (glitch_value >> 4)) & 1) != 0;
        let new_bit = ((effective_counter >> (new >> 4)) & 1) != 0;
        let force_glitch = false; /* only set on CGB-D and AGB */

        if !self.is_cgb && old_bit && !glitch_bit {
            self.s.apu.noise_feedback_latch = self.lfsr_feedback();
        }

        /* Step LFSR */
        if (old_bit == new_bit && new_bit != glitch_bit) || force_glitch {
            if new_bit {
                /* Category 1 */
                if self.s.model >= MODEL_CGB_E {
                    if (new & 0x80) == 0 {
                        self.step_lfsr(0);
                    } else {
                        let t1: u8 = (old >> 4) & 7;
                        let t2: u8 = (new >> 4) & 7;

                        if (t1 ^ 7) + t2 > 7 || ((t1 ^ 7) & t2) != 0 {
                            /* Copy bit 8 to bit 7 */
                            {
                                let n = &mut self.s.apu.noise_channel;
                                n.lfsr &= !0x80;
                                n.lfsr |= (n.lfsr >> 1) & 0x80;
                            }

                            if (t1 == 0 || t1 == 4) && t2 == 3 {
                                let n = &mut self.s.apu.noise_channel;
                                n.lfsr &= (n.lfsr >> 1) | 0x545;
                                self.update_lfsr(0);
                            } else if t1 == 2 && t2 == 3 {
                                let n = &mut self.s.apu.noise_channel;
                                let mut mask: u16 = 0x555;
                                if (n.lfsr & 0xC) == 0xC {
                                    mask |= 8;
                                }
                                if (n.lfsr & 0xC00) == 0xC00 {
                                    mask |= 0x800;
                                }
                                n.lfsr &= (n.lfsr >> 1) | mask;
                                self.update_lfsr(0);
                            }
                            if !self.s.apu.noise_channel.narrow && old_narrow && self.s.apu.lfsr_stepped_in_narrow {
                                if self.s.apu.lfsr_bit_7_before_step {
                                    self.s.apu.noise_channel.lfsr |= 0x40;
                                } else {
                                    self.s.apu.noise_channel.lfsr &= !0x40;
                                }
                            }
                            let n = &mut self.s.apu.noise_channel;
                            n.lfsr |= if n.narrow { 0x4040 } else { 0x4000 };
                            self.s.apu.lfsr_stepped_in_narrow = self.s.apu.noise_channel.narrow;
                        }
                    }
                }
                /* CGB-D is not supported; pre-CGB-D models do nothing here */
            } else {
                /* Category 2 */
                if self.s.model >= MODEL_CGB_E {
                    let glitch: u8 = if (new & 0x80) != 0 {
                        CATEGORY2_GLITCH_MAP[(((old & 0x70) >> 1) | ((new & 0x70) >> 4)) as usize]
                    } else {
                        0
                    };
                    match glitch {
                        1 | 6 => {
                            self.step_lfsr(0);
                            let n = &mut self.s.apu.noise_channel;
                            if glitch == 6 {
                                if (n.narrow && (n.lfsr & 0x71) == 0x20) || (n.lfsr & 0x71) == 0x61 {
                                    n.lfsr &= !0x20;
                                }
                                if (n.lfsr & 0x7001) == 0x2000 || (n.lfsr & 0x7001) == 0x6001 {
                                    n.lfsr &= !0x2000;
                                }
                            }
                            if (n.lfsr & 0x3) == 2 {
                                n.lfsr &= !2;
                            }
                        }
                        2 => {
                            let prev = self.s.apu.noise_channel.lfsr;
                            self.step_lfsr(0);
                            self.s.apu.noise_channel.lfsr &= prev | 1;
                        }
                        5 | 3 => {
                            let n = &mut self.s.apu.noise_channel;
                            if glitch == 5 {
                                if (n.lfsr & 0x3) == 2 {
                                    n.lfsr &= if n.narrow { !0x4040 } else { !0x4000 };
                                }
                                if (n.lfsr & 0x19) == 8 {
                                    n.lfsr &= !8;
                                }
                            }
                            n.lfsr &= !1;
                            n.lfsr |= (n.lfsr >> 1) & 1;

                            self.update_lfsr(0);
                            self.s.apu.lfsr_stepped_in_narrow = self.s.apu.noise_channel.narrow;
                        }
                        4 => {
                            let prev = self.s.apu.noise_channel.lfsr;
                            self.step_lfsr(0);
                            let n = &mut self.s.apu.noise_channel;
                            n.lfsr &= prev | if n.narrow { !0x2022 } else { !0x2002 };
                        }
                        _ => {
                            self.step_lfsr(0);
                        }
                    }
                } else {
                    self.clock_lfsr(0);
                }
            }
        } else if !old_bit && new_bit {
            if self.s.model <= MODEL_CGB_C {
                let previous_narrow = self.s.apu.noise_channel.narrow;
                self.s.apu.noise_channel.narrow = true;
                self.clock_lfsr(0);
                self.s.apu.noise_channel.narrow = previous_narrow;
                if (new & 0xf0) <= 0x20 && glitch_bit && (effective_counter & 8) == 0 {
                    self.step_lfsr(0);
                    let n = &mut self.s.apu.noise_channel;
                    n.lfsr &= !(if n.narrow { 0x4040u16 } else { 0x4000 });
                    n.lfsr |= (n.lfsr & if n.narrow { 0x2020 } else { 0x2000 }) << 1;
                }
            } else {
                self.step_lfsr(0);
            }
        } else if self.s.model <= MODEL_CGB_C {
            if (new & 0xf0) <= 0x20 && !glitch_bit && !new_bit && !old_bit && (effective_counter & 8) != 0 {
                self.step_lfsr(0);
            }
        }
        if !self.is_cgb && glitch_bit && !new_bit {
            self.s.apu.noise_feedback_latch = self.lfsr_feedback();
        }
    }

    /// GB_apu_write
    pub fn apu_write(&mut self, mut reg: u8, mut value: u8) {
        self.apu_run(true);
        let r = reg as usize;
        if !self.s.apu.global_enable
            && r != IO_NR52
            && r < IO_WAV_START
            && (self.is_cgb || (r != IO_NR11 && r != IO_NR21 && r != IO_NR31 && r != IO_NR41))
        {
            return;
        }

        if r >= IO_WAV_START && r <= IO_WAV_END && self.s.apu.is_active[WAVE] {
            if !self.is_cgb && !self.s.apu.wave_channel.wave_form_just_read {
                return;
            }
            reg = IO_WAV_START as u8 + self.s.apu.wave_channel.current_sample_index / 2;
        }
        let r = reg as usize;

        let mut reconnect_dac = false;
        if !self.is_cgb && (r == IO_NR12 || r == IO_NR22 || r == IO_NR30 || r == IO_NR42) {
            reconnect_dac = true;
            for i in 0..N_CHANNELS {
                reconnect_dac &= !self.apu_is_dac_enabled(i);
            }
        }

        match r {
            /* Globals */
            IO_NR50 | IO_NR51 => {
                self.s.io[r] = value;
                for i in (0..N_CHANNELS).rev() {
                    let s = self.s.apu.samples[i] as i8;
                    self.update_sample_internal(i, s, 0, true);
                }
            }
            IO_NR52 => {
                let old_pulse_lengths: [u8; 4] = [
                    self.s.apu.square_channels[0].pulse_length as u8,
                    self.s.apu.square_channels[1].pulse_length as u8,
                    self.s.apu.wave_channel.pulse_length as u8,
                    self.s.apu.noise_channel.pulse_length as u8,
                ];
                if (value & 0x80) != 0 && !self.s.apu.global_enable {
                    self.apu_init();
                    self.s.apu.global_enable = true;
                } else if (value & 0x80) == 0 && self.s.apu.global_enable {
                    for i in (0..N_CHANNELS).rev() {
                        self.update_sample(i, 0, 0);
                    }
                    self.s.apu = Apu::default();
                    for b in self.s.io[IO_NR10..IO_WAV_START].iter_mut() {
                        *b = 0;
                    }
                    self.s.apu.global_enable = false;
                    self.s.apu.apu_cycles_in_2mhz = true;
                }

                if !self.is_cgb && (value & 0x80) != 0 {
                    self.s.apu.square_channels[0].pulse_length = old_pulse_lengths[0] as u16;
                    self.s.apu.square_channels[1].pulse_length = old_pulse_lengths[1] as u16;
                    self.s.apu.wave_channel.pulse_length = old_pulse_lengths[2] as u16;
                    self.s.apu.noise_channel.pulse_length = old_pulse_lengths[3] as u16;
                }
            }

            /* Square channels */
            IO_NR10 => {
                if self.s.apu.square_sweep_calculate_countdown != 0
                    || self.s.apu.square_sweep_calculate_countdown_reload_timer != 0
                {
                    self.nr10_write_glitch(value);
                }
                let mut old_negate = (self.s.io[IO_NR10] & 8) != 0;
                self.s.io[IO_NR10] = value;
                if self.s.model <= MODEL_CGB_C {
                    old_negate = true;
                }
                if self.s.apu.shadow_sweep_sample_length as u32
                    + self.s.apu.channel1_completed_addend as u32
                    + old_negate as u32
                    > 0x7FF
                    && (value & 8) == 0
                {
                    self.s.apu.is_active[SQUARE_1] = false;
                    self.update_sample(SQUARE_1, 0, 0);
                }
                self.trigger_sweep_calculation();
            }

            IO_NR11 | IO_NR21 => {
                let index = if r == IO_NR21 { SQUARE_2 } else { SQUARE_1 };
                self.s.apu.square_channels[index].pulse_length = 0x40 - (value & 0x3F) as u16;
                if !self.s.apu.global_enable {
                    value &= 0x3F;
                }
            }

            IO_NR12 | IO_NR22 => {
                let index = if r == IO_NR22 { SQUARE_2 } else { SQUARE_1 };
                if (value & 0xF8) == 0 {
                    /* This disables the DAC */
                    self.s.io[r] = value;
                    self.s.apu.is_active[index] = false;
                    self.s.apu.square_clock_active[index] = false;
                    self.update_sample(index, 0, 0);
                } else if self.s.apu.is_active[index] {
                    let model = self.s.model;
                    let old = self.s.io[r];
                    let ch = &mut self.s.apu.square_channels[index];
                    nrx2_glitch(
                        model,
                        &mut ch.current_volume,
                        value,
                        old,
                        &mut ch.volume_countdown,
                        &mut ch.envelope_clock,
                    );
                    self.update_square_sample(index, 0);
                }
            }

            IO_NR13 | IO_NR23 => {
                let index = if r == IO_NR23 { SQUARE_2 } else { SQUARE_1 };
                let ch = &mut self.s.apu.square_channels[index];
                ch.sample_length &= !0xFF;
                ch.sample_length |= value as u16;
                if ch.just_reloaded {
                    ch.sample_countdown = ((ch.sample_length ^ 0x7FF) * 2) + 1;
                }
            }

            IO_NR14 | IO_NR24 => self.write_nrx4_square(r, value),

            /* Wave channel */
            IO_NR30 => {
                self.s.apu.wave_channel.enable = (value & 0x80) != 0;
                if !self.s.apu.wave_channel.enable {
                    self.s.apu.wave_channel.pulsed = false;
                    if self.s.apu.is_active[WAVE] {
                        if self.s.apu.wave_channel.sample_countdown == 0 {
                            self.s.apu.wave_channel.current_sample_byte =
                                self.s.io[IO_WAV_START + (self.s.regs[REG_PC] & 0xF) as usize];
                        } else if self.s.apu.wave_channel.wave_form_just_read && self.s.model <= MODEL_CGB_C {
                            self.s.apu.wave_channel.current_sample_byte = self.s.io[IO_WAV_START + (IO_NR30 & 0xF)];
                        }
                    }
                    self.s.apu.is_active[WAVE] = false;
                    self.update_sample(WAVE, 0, 0);
                }
            }
            IO_NR31 => {
                self.s.apu.wave_channel.pulse_length = 0x100 - value as u16;
            }
            IO_NR32 => {
                self.s.apu.wave_channel.shift = [4u8, 0, 1, 2][((value >> 5) & 3) as usize];
                if self.s.apu.is_active[WAVE] {
                    self.update_wave_sample(0);
                }
            }
            IO_NR33 => {
                let w = &mut self.s.apu.wave_channel;
                w.sample_length &= !0xFF;
                w.sample_length |= value as u16;
                if w.bugged_read_countdown == 1 {
                    w.sample_countdown = w.sample_length ^ 0x7FF;
                }
            }
            IO_NR34 => self.write_nr34(value),

            /* Noise Channel */
            IO_NR41 => {
                self.s.apu.noise_channel.pulse_length = 0x40 - (value & 0x3F) as u16;
            }

            IO_NR42 => {
                if (value & 0xF8) == 0 {
                    /* This disables the DAC */
                    if self.s.apu.is_active[NOISE] && (self.s.io[IO_NR43] & 7) != 0 {
                        if self.s.apu.noise_channel.counter_countdown <= 2 {
                            self.s.apu.noise_channel.counter = self.s.apu.noise_channel.counter.wrapping_add(1);
                        }
                        self.s.apu.noise_background_counter_active = false;
                    }
                    if !self.is_cgb {
                        self.s.apu.noise_background_counter_active = false;
                    }

                    self.s.io[r] = value;
                    self.s.apu.is_active[NOISE] = false;
                    self.update_sample(NOISE, 0, 0);
                    self.s.apu.noise_counter_active = false;
                } else if self.s.apu.is_active[NOISE] {
                    let model = self.s.model;
                    let old = self.s.io[r];
                    let n = &mut self.s.apu.noise_channel;
                    nrx2_glitch(
                        model,
                        &mut n.current_volume,
                        value,
                        old,
                        &mut n.volume_countdown,
                        &mut n.envelope_clock,
                    );
                    let n = &self.s.apu.noise_channel;
                    let v = if n.current_lfsr_sample { n.current_volume as i8 } else { 0 };
                    self.update_sample(NOISE, v, 0);
                }
            }

            IO_NR43 => {
                if self.s.apu.noise_channel.countdown_reloaded {
                    let mut divisor: u32 = ((value & 0x07) as u32) << 2;
                    if divisor == 0 {
                        divisor = 2;
                    }
                    let align = (self.s.apu.noise_channel.alignment & 3) as usize;
                    let extra: u32 = if divisor == 2 {
                        0
                    } else if self.s.model > MODEL_CGB_C {
                        [2u32, 1, 0, 3][align]
                    } else {
                        [2u32, 1, 4, 3][align]
                    };
                    self.s.apu.noise_channel.counter_countdown = (divisor + extra) as u8;
                }
                if self.s.model <= MODEL_CGB_C {
                    if self.s.apu.noise_channel.countdown_reloaded {
                        let counter = self.s.apu.noise_channel.counter;
                        let nr43 = self.s.io[IO_NR43];
                        let old_bit = ((counter >> (nr43 >> 4)) & 1) != 0;
                        let glitch_bit = ((counter >> 7) & 1) != 0;
                        let new_bit = ((counter >> (value >> 4)) & 1) != 0;

                        if !old_bit && new_bit && glitch_bit {
                            let previous_counter: u16 = counter.wrapping_sub(1) & 0x3FFF;
                            let old_bit = ((previous_counter >> (nr43 >> 4)) & 1) != 0;
                            let glitch_bit = ((previous_counter >> 7) & 1) != 0;
                            let new_bit = ((previous_counter >> (value >> 4)) & 1) != 0;
                            if old_bit && !new_bit && glitch_bit {
                                self.step_lfsr(0);
                            }
                        }
                    }
                    self.nr43_write(0xff);
                }
                self.nr43_write(value);
            }

            IO_NR44 => {
                if (value & 0x80) != 0 {
                    self.s.apu.noise_channel.envelope_clock.locked = false;
                    self.s.apu.noise_channel.envelope_clock.clock = false;
                    if !self.is_cgb && (self.s.apu.noise_channel.alignment & 3) != 0 {
                        self.s.apu.noise_channel.dmg_delayed_start = 6;
                    } else {
                        self.s.apu.noise_channel.lfsr = 0;
                        self.prepare_noise_start();

                        let nr42 = self.s.io[IO_NR42];
                        let n = &mut self.s.apu.noise_channel;
                        n.current_volume = nr42 >> 4;
                        n.current_lfsr_sample = false;
                        n.volume_countdown = nr42 & 7;
                        n.did_step_counter = (n.alignment & 3) == 2;

                        if (nr42 & 0xF8) != 0 {
                            self.s.apu.is_active[NOISE] = true;
                            self.update_sample(NOISE, 0, 0);
                        }

                        let n = &mut self.s.apu.noise_channel;
                        if n.pulse_length == 0 {
                            n.pulse_length = 0x40;
                            n.length_enabled = false;
                        }
                    }
                }

                /* APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once. */
                if (value & 0x40) != 0
                    && !self.s.apu.noise_channel.length_enabled
                    && (self.s.apu.div_divider & 1) != 0
                    && self.s.apu.noise_channel.pulse_length != 0
                {
                    self.s.apu.noise_channel.pulse_length -= 1;
                    if self.s.apu.noise_channel.pulse_length == 0 {
                        if (value & 0x80) != 0 {
                            self.s.apu.noise_channel.pulse_length = 0x3F;
                        } else {
                            self.s.apu.is_active[NOISE] = false;
                            self.update_sample(NOISE, 0, 0);
                        }
                    }
                }
                self.s.apu.noise_channel.length_enabled = (value & 0x40) != 0;
            }
            _ => {}
        }
        self.s.io[r] = value;
        if reconnect_dac {
            for i in 0..N_CHANNELS {
                if self.apu_is_dac_enabled(i) {
                    self.apu_output.dac_discharge[i] = 1.0;
                }
            }
        }
    }

    fn write_nrx4_square(&mut self, r: usize, value: u8) {
        let index = if r == IO_NR24 { SQUARE_2 } else { SQUARE_1 };
        let model = self.s.model;
        let was_active = self.s.apu.is_active[index];
        let nrx2_reg = if index == SQUARE_1 { IO_NR12 } else { IO_NR22 };
        /* TODO: When the sample length changes right before being updated from ≥$700 to <$700, the countdown
                 should change to the old length, but the current sample should not change. Because our write
                 timing isn't accurate to the T-cycle, we hack around it by stepping the sample index backwards. */
        if (value & 0x80) == 0 && self.s.apu.is_active[index] && (self.s.io[r] & 0x7) == 7 && (value & 7) != 7 {
            let ch = &mut self.s.apu.square_channels[index];
            if model == MODEL_CGB_E || model == MODEL_CGB_D || (ch.sample_countdown & 1) != 0 {
                if ch.did_tick && (ch.sample_countdown >> 1) == (ch.sample_length ^ 0x7FF) {
                    ch.current_sample_index = ch.current_sample_index.wrapping_sub(1);
                    ch.current_sample_index &= 7;
                    ch.sample_surpressed = false;
                }
            }
        }

        let old_sample_length;
        {
            let ch = &mut self.s.apu.square_channels[index];
            old_sample_length = ch.sample_length;
            ch.sample_length &= 0xFF;
            ch.sample_length |= ((value & 7) as u16) << 8;
            if ch.just_reloaded {
                ch.sample_countdown = ((ch.sample_length ^ 0x7FF) * 2) + 1;
            }
        }
        if (value & 0x80) != 0 {
            self.s.apu.square_clock_active[index] = (self.s.io[nrx2_reg] & 0xF8) != 0;
            let lf_div = self.s.apu.lf_div;
            let double = self.s.cgb_double_speed;
            let is_active = self.s.apu.is_active[index];
            let mut force_unsurpressed = false;
            {
                let ch = &mut self.s.apu.square_channels[index];
                ch.envelope_clock.locked = false;
                ch.envelope_clock.clock = false;
                ch.did_tick = false;
                if !is_active {
                    if model == MODEL_CGB_E || model == MODEL_CGB_D {
                        if (value & 4) == 0
                            && (((ch.sample_countdown as i32 - ch.delay as i32) / 2) & 0x400) == 0
                        {
                            ch.current_sample_index = ch.current_sample_index.wrapping_add(1);
                            ch.current_sample_index &= 0x7;
                            force_unsurpressed = true;
                        }
                    }
                    let sign: i32 = if model < MODEL_CGB_D && double { 1 } else { -1 };
                    ch.delay = (6 + lf_div as i32 * sign) as u8;
                    ch.sample_countdown = ((ch.sample_length ^ 0x7FF) * 2).wrapping_add(ch.delay as u16);
                } else {
                    let mut extra_delay: u32 = 0;
                    if model == MODEL_CGB_E || model == MODEL_CGB_D {
                        if !ch.just_reloaded
                            && (value & 4) == 0
                            && (((ch.sample_countdown as i32 - 1 - ch.delay as i32) / 2) & 0x400) == 0
                        {
                            ch.current_sample_index = ch.current_sample_index.wrapping_add(1);
                            ch.current_sample_index &= 0x7;
                            ch.sample_surpressed = false;
                        } else if ch.sample_length == 0x7FF && old_sample_length != 0x7FF && ch.sample_surpressed {
                            extra_delay += 2;
                        }
                    }
                    /* Timing quirk: if already active, sound starts 2 (2MHz) ticks earlier.*/
                    ch.delay = (4u32.wrapping_sub(lf_div as u32).wrapping_add(extra_delay)) as u8;
                    ch.sample_countdown = ((ch.sample_length ^ 0x7FF) * 2).wrapping_add(ch.delay as u16);
                }
                ch.current_volume = self.s.io[nrx2_reg] >> 4;
            }
            if self.s.apu.is_active[index] {
                self.update_square_sample(index, 0);
            }

            self.s.apu.square_channels[index].volume_countdown = self.s.io[nrx2_reg] & 7;

            if (self.s.io[nrx2_reg] & 0xF8) != 0 && !self.s.apu.is_active[index] {
                self.s.apu.is_active[index] = true;
                self.update_sample(index, 0, 0);
                self.s.apu.square_channels[index].sample_surpressed = !force_unsurpressed;
            }
            {
                let ch = &mut self.s.apu.square_channels[index];
                if ch.pulse_length == 0 {
                    ch.pulse_length = 0x40;
                    ch.length_enabled = false;
                }
            }

            if index == SQUARE_1 {
                let nr10 = self.s.io[IO_NR10];
                let is_cgb = self.is_cgb;
                let apu = &mut self.s.apu;
                apu.square_sweep_instant_calculation_done = false;
                apu.shadow_sweep_sample_length = 0;
                apu.channel1_completed_addend = 0;
                if (nr10 & 7) != 0 {
                    /* APU bug: if shift is nonzero, overflow check also occurs on trigger */
                    apu.square_sweep_calculate_countdown = nr10 & 0x7;
                    if (apu.lf_div ^ (!double) as u8) != 0 && model <= MODEL_CGB_C {
                        apu.square_sweep_calculate_countdown_reload_timer = 3;
                    } else {
                        apu.square_sweep_calculate_countdown_reload_timer = 2;
                    }
                    apu.unshifted_sweep = false;
                    if !was_active {
                        apu.square_sweep_calculate_countdown_reload_timer += 1;
                    }
                    apu.sweep_length_addend = apu.square_channels[SQUARE_1].sample_length;
                    apu.sweep_length_addend >>= nr10 & 7;
                } else {
                    apu.sweep_length_addend = 0;
                }
                apu.channel_1_restart_hold =
                    (2i32 - apu.lf_div as i32 + (is_cgb && model != MODEL_CGB_D) as i32 * 2) as u8;
                apu.square_sweep_countdown = ((nr10 >> 4) & 7) ^ 7;
            }
        }

        /* APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once. */
        if (value & 0x40) != 0
            && !self.s.apu.square_channels[index].length_enabled
            && (self.s.apu.div_divider & 1) != 0
            && self.s.apu.square_channels[index].pulse_length != 0
        {
            self.s.apu.square_channels[index].pulse_length -= 1;
            if self.s.apu.square_channels[index].pulse_length == 0 {
                if (value & 0x80) != 0 {
                    self.s.apu.square_channels[index].pulse_length = 0x3F;
                } else {
                    self.s.apu.is_active[index] = false;
                    self.update_sample(index, 0, 0);
                }
            }
        }
        self.s.apu.square_channels[index].length_enabled = (value & 0x40) != 0;
    }

    fn write_nr34(&mut self, value: u8) {
        {
            let w = &mut self.s.apu.wave_channel;
            w.sample_length &= 0xFF;
            w.sample_length |= ((value & 7) as u16) << 8;
        }
        if (value & 0x80) != 0 {
            self.s.apu.wave_channel.pulsed = true;
            /* DMG bug: wave RAM gets corrupted if the channel is retriggerred 1 cycle before the APU
                        reads from it. */
            if !self.is_cgb && self.s.apu.is_active[WAVE] && self.s.apu.wave_channel.sample_countdown == 0 {
                let offset = (((self.s.apu.wave_channel.current_sample_index as usize) + 1) >> 1) & 0xF;

                if offset < 4 {
                    self.s.io[IO_WAV_START] = self.s.io[IO_WAV_START + offset];
                } else {
                    let a = self.s.io[IO_WAV_START];
                    let b = self.s.io[IO_WAV_START + (offset & !3)];
                    let c = self.s.io[IO_WAV_START + offset];
                    self.s.io[IO_WAV_START + (offset & !3)] = (a & b) | (a & c) | (b & c);
                    for k in 0..4 {
                        self.s.io[IO_WAV_START + k] = self.s.io[IO_WAV_START + (offset & !3) + k];
                    }
                }
            }
            self.s.apu.wave_channel.current_sample_index = 0;
            if self.s.apu.is_active[WAVE] && self.s.apu.wave_channel.sample_countdown == 0 {
                self.s.apu.wave_channel.current_sample_byte = self.s.io[IO_WAV_START];
            }
            if self.s.apu.wave_channel.enable {
                self.s.apu.is_active[WAVE] = true;
                let w = &self.s.apu.wave_channel;
                let v = (w.current_sample_byte >> 4) >> w.shift;
                self.update_sample(WAVE, v as i8, 0);
            }
            let w = &mut self.s.apu.wave_channel;
            w.sample_countdown = (w.sample_length ^ 0x7FF) + 3;
            if w.pulse_length == 0 {
                w.pulse_length = 0x100;
                w.length_enabled = false;
            }
        }

        /* APU glitch - if length is enabled while the DIV-divider's LSB is 1, tick the length once. */
        if (value & 0x40) != 0
            && !self.s.apu.wave_channel.length_enabled
            && (self.s.apu.div_divider & 1) != 0
            && self.s.apu.wave_channel.pulse_length != 0
        {
            self.s.apu.wave_channel.pulse_length -= 1;
            if self.s.apu.wave_channel.pulse_length == 0 {
                if (value & 0x80) != 0 {
                    self.s.apu.wave_channel.pulse_length = 0xFF;
                } else {
                    self.s.apu.is_active[WAVE] = false;
                    self.update_sample(WAVE, 0, 0);
                }
            }
        }
        self.s.apu.wave_channel.length_enabled = (value & 0x40) != 0;
    }

    /// GB_set_sample_rate
    pub fn set_sample_rate(&mut self, sample_rate: u32) {
        self.apu_output.sample_rate = sample_rate;
        if sample_rate != 0 {
            let model = if self.is_cgb { "cgb" } else { "dmg" };
            if let Some(c) = lookup_rate_constants(model, sample_rate, self.clock_rate) {
                self.apu_output.highpass_rate = f64::from_bits(c.highpass_rate_bits);
                self.apu_output.max_cycles_per_sample = c.max_cycles_per_sample;
                self.apu_output.quick_fraction_multiply_cache = c.quick_fraction_multiply_cache;
                return;
            }
            /* Not tabulated: fall back to the host math library. */
            let clock = self.clock_rate as f64;
            self.apu_output.highpass_rate = 0.999958f64.powf(clock / sample_rate as f64);
            self.apu_output.max_cycles_per_sample = (clock / 2.0 / sample_rate as f64).ceil() as u32;
            self.apu_output.quick_fraction_multiply_cache[0] =
                (sample_rate as f64 * 2.0 / clock * (1u32 << 28) as f64).round() as u32;
            for i in 1..QUICK_MULTIPLY_COUNT {
                self.apu_output.quick_fraction_multiply_cache[i] =
                    self.apu_output.quick_fraction_multiply_cache[0].wrapping_mul(i as u32 + 1);
            }
        } else {
            self.apu_output.max_cycles_per_sample = 0x400;
        }
    }

    /// GB_set_highpass_filter_mode
    pub fn set_highpass_filter_mode(&mut self, mode: u8) {
        self.apu_output.highpass_mode = mode;
    }
}
