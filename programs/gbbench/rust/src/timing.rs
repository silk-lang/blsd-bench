//! DIV/TIMA, serial (no partner), IR and cycle advancing (timing.c).

use crate::gb::*;

const TAC_TRIGGER_BITS: [u16; 4] = [512, 8, 32, 128];

const IR_DECAY: i32 = 23000;
const IR_NOISE: i32 = 2048;
const IR_WARMUP: i32 = 32000;
const IR_DECAY_MAX: i32 = IR_DECAY + IR_NOISE + IR_DECAY;
const IR_WARMUP_MAX: i32 = IR_WARMUP + IR_NOISE;

impl Gb {
    /// GB_timing_sync (GB_DISABLE_TIMEKEEPING variant)
    #[inline]
    pub fn timing_sync(&mut self) {
        if self.cycles_since_last_sync < (LCDC_PERIOD / 3) as u64 {
            return;
        }
        self.cycles_since_last_sync = 0;
    }

    fn ir_noise(&self) -> u16 {
        let mut noise: u16 = ((9u32.wrapping_add(self.s.div_counter as u32)).wrapping_mul(127)
            ^ (self.s.display_cycles as u32).wrapping_mul(137)) as u16;
        noise >>= 3;
        noise %= IR_NOISE as u16;
        noise
    }

    fn ir_run(&mut self, cycles: u32) {
        if self.s.model > MODEL_CGB_E || !self.s.cgb_mode {
            return;
        }
        let is_sensing = (self.s.io[IO_RP] & 0xC0) == 0xC0;
        let mut input = self.s.infrared_input || self.mbc.cart_ir || (self.s.io[IO_RP] & 1) != 0;
        if is_sensing {
            self.s.ir_warmup = (self.s.ir_warmup as u32).wrapping_add(cycles) as i32;
            if self.s.ir_warmup > IR_WARMUP_MAX {
                self.s.ir_warmup = IR_WARMUP_MAX;
            }
        } else {
            self.s.ir_warmup = (self.s.ir_warmup as u32).wrapping_sub(cycles) as i32;
            if self.s.ir_warmup < 0 {
                self.s.ir_warmup = 0;
            }
            input = false;
        }

        if self.s.ir_warmup < IR_WARMUP {
            input = false;
        } else if self.s.ir_warmup != IR_WARMUP_MAX {
            input &= (self.ir_noise() as i32) < self.s.ir_warmup - IR_WARMUP;
        }

        if input {
            self.s.ir_decay = (self.s.ir_decay as u32).wrapping_add(cycles) as i32;
            if self.s.ir_decay > IR_DECAY_MAX {
                self.s.ir_decay = IR_DECAY_MAX;
            }
        } else {
            self.s.ir_decay = (self.s.ir_decay as u32).wrapping_sub(cycles) as i32;
            if self.s.ir_decay < 0 {
                self.s.ir_decay = 0;
            }
        }

        if self.s.ir_decay >= IR_DECAY && self.s.ir_decay < IR_DECAY + IR_NOISE {
            input &= (self.ir_noise() as i32) > self.s.ir_decay - IR_DECAY;
        } else if self.s.ir_decay >= IR_DECAY + IR_NOISE {
            input = false;
        }

        self.s.effective_ir_input = input;
    }

    #[inline]
    fn advance_tima_state_machine(&mut self) {
        if self.s.tima_reload_state == TIMA_RELOADED {
            self.s.tima_reload_state = TIMA_RUNNING;
        } else if self.s.tima_reload_state == TIMA_RELOADING {
            self.s.io[IO_IF] |= 4;
            self.s.tima_reload_state = TIMA_RELOADED;
        }
    }

    fn increase_tima(&mut self) {
        self.s.io[IO_TIMA] = self.s.io[IO_TIMA].wrapping_add(1);
        if self.s.io[IO_TIMA] == 0 {
            self.s.io[IO_TIMA] = self.s.io[IO_TMA];
            self.s.tima_reload_state = TIMA_RELOADING;
        }
    }

    /// GB_serial_master_edge
    pub fn serial_master_edge(&mut self) {
        self.s.serial_master_clock ^= true;

        if !self.s.serial_master_clock && (self.s.io[IO_SC] & 0x81) == 0x81 {
            self.s.serial_count = self.s.serial_count.wrapping_add(1);
            if self.s.serial_count == 8 {
                self.s.serial_count = 0;
                self.s.io[IO_SC] &= !0x80;
                self.s.io[IO_IF] |= 8;
            }

            self.s.io[IO_SB] <<= 1;
            /* No serial_transfer_bit_end_callback */
            self.s.io[IO_SB] |= 1;
        }
    }

    /// GB_set_internal_div_counter
    pub fn set_internal_div_counter(&mut self, value: u16) {
        /* TIMA increases when a specific high-bit becomes a low-bit. */
        let triggers = self.s.div_counter & !value;
        if (self.s.io[IO_TAC] & 4) != 0 && (triggers & TAC_TRIGGER_BITS[(self.s.io[IO_TAC] & 3) as usize]) != 0 {
            self.increase_tima();
        }

        if triggers & self.s.serial_mask as u16 != 0 {
            self.serial_master_edge();
        }

        let apu_bit: u16 = if self.s.cgb_double_speed { 0x2000 } else { 0x1000 };
        if triggers & apu_bit != 0 {
            self.apu_div_event();
        } else {
            let secondary_triggers = !self.s.div_counter & value;
            if secondary_triggers & apu_bit != 0 {
                self.apu_div_secondary_event();
            }
        }
        self.s.div_counter = value;
    }

    fn timers_run(&mut self, cycles: u8) {
        if self.s.stopped {
            if self.is_cgb {
                self.s.apu.apu_cycles = self.s.apu.apu_cycles.wrapping_add(1 << (!self.s.cgb_double_speed) as u32);
            }
            self.apu_output.sample_cycles = self
                .apu_output
                .sample_cycles
                .wrapping_add((self.apu_output.sample_rate << (!self.s.cgb_double_speed) as u32) << 1);
            return;
        }

        /* GB_STATE_MACHINE(gb, div, cycles, 1) */
        self.s.div_cycles = self.s.div_cycles.wrapping_add(cycles as i32);
        if self.s.div_cycles <= 0 {
            return;
        }
        let mut resume_at_2 = false;
        match self.s.div_state {
            1 => {}
            2 => resume_at_2 = true,
            _ => {
                /* GB_SLEEP(gb, div, 1, 3) */
                self.s.div_cycles -= 3;
                if self.s.div_cycles <= 0 {
                    self.s.div_state = 1;
                    return;
                }
            }
        }
        loop {
            if !resume_at_2 {
                self.advance_tima_state_machine();
                let v = self.s.div_counter.wrapping_add(4);
                self.set_internal_div_counter(v);
                self.s.apu.apu_cycles = self.s.apu.apu_cycles.wrapping_add(1 << (!self.s.cgb_double_speed) as u32);
                self.apu_output.sample_cycles = self
                    .apu_output
                    .sample_cycles
                    .wrapping_add((self.apu_output.sample_rate << (!self.s.cgb_double_speed) as u32) << 1);
                /* GB_SLEEP(gb, div, 2, 4) */
                self.s.div_cycles -= 4;
                if self.s.div_cycles <= 0 {
                    self.s.div_state = 2;
                    return;
                }
            }
            resume_at_2 = false;
            if self.s.apu.pending_envelope_tick {
                self.apu_delayed_envelope_tick();
            }
        }
    }

    /// GB_advance_cycles
    pub fn advance_cycles(&mut self, mut cycles: u8) {
        if self.s.speed_switch_countdown != 0 {
            if self.s.speed_switch_countdown == cycles {
                self.s.cgb_double_speed ^= true;
                self.s.speed_switch_countdown = 0;
            } else if self.s.speed_switch_countdown > cycles {
                self.s.speed_switch_countdown -= cycles;
            } else {
                let old_cycles = self.s.speed_switch_countdown;
                cycles -= old_cycles;
                self.s.speed_switch_countdown = 0;
                self.advance_cycles(old_cycles);
                self.s.cgb_double_speed ^= true;
            }
        }
        self.s.apu.pcm_mask = [0xFF, 0xFF];
        // Affected by speed boost
        self.s.dma_cycles = cycles as u16;

        self.timers_run(cycles);
        /* camera_run: no camera */

        if self.s.speed_switch_halt_countdown != 0 {
            self.s.speed_switch_halt_countdown -= cycles as i32;
            if self.s.speed_switch_halt_countdown <= 0 {
                self.s.speed_switch_halt_countdown = 0;
                self.s.halted = false;
            }
        }

        if self.s.speed_switch_freeze != 0 {
            if self.s.speed_switch_freeze >= cycles {
                self.s.speed_switch_freeze -= cycles;
                return;
            }
            cycles -= self.s.speed_switch_freeze;
            self.s.speed_switch_freeze = 0;
        }

        if !self.s.cgb_double_speed {
            cycles <<= 1;
        }

        // Not affected by speed boost
        if self.s.io[IO_LCDC] & LCDC_ENABLE != 0 {
            self.s.double_speed_alignment = self.s.double_speed_alignment.wrapping_add(cycles);
        }
        self.cycles_since_last_sync += cycles as u64;
        self.cycles_since_run = self.cycles_since_run.wrapping_add(cycles as u32);

        if self.s.data_bus_decay_countdown != 0 {
            if self.s.data_bus_decay_countdown <= cycles as u32 {
                self.s.data_bus_decay_countdown = 0;
                self.s.data_bus = 0xFF;
            } else {
                self.s.data_bus_decay_countdown -= cycles as u32;
            }
        }

        self.joypad_run(cycles as u32);
        if self.apu_is_due() {
            self.apu_run(false);
        }
        self.display_run(cycles as u32, false);
        if !self.s.stopped {
            self.dma_run();
        }
        self.ir_run(cycles as u32);
        /* rtc_run: no RTC cartridges */
    }

    /// GB_emulate_timer_glitch
    pub fn emulate_timer_glitch(&mut self, old_tac: u8, new_tac: u8) {
        if old_tac & 4 == 0 {
            return;
        }
        let old_clocks = TAC_TRIGGER_BITS[(old_tac & 3) as usize];
        let new_clocks = TAC_TRIGGER_BITS[(new_tac & 3) as usize];

        if self.s.div_counter & old_clocks != 0 {
            if (new_tac & 4) == 0 || (self.s.div_counter & new_clocks) == 0 {
                self.increase_tima();
            }
        }
    }
}
