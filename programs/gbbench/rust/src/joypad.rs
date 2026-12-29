//! Key mask, JOYP register and joypad interrupt (joypad.c), with bouncing
//! emulation disabled and no faux analog input.

use crate::gb::*;

impl Gb {
    #[inline]
    fn get_input(&self, key: usize) -> bool {
        /* key_bounce_timing is always 0 with bouncing emulation disabled */
        self.keys[key]
    }

    /// GB_update_joyp
    pub fn update_joyp(&mut self) {
        let previous_state = self.s.io[IO_JOYP] & 0xF;
        let key_selection = (self.s.io[IO_JOYP] >> 4) & 3;
        self.s.io[IO_JOYP] &= 0xF0;
        match key_selection {
            3 => {
                /* Nothing is wired, all up */
                self.s.io[IO_JOYP] |= 0x0F;
            }
            2 => {
                /* Direction keys */
                for i in 0..4 {
                    self.s.io[IO_JOYP] |= (!self.get_input(i) as u8) << i;
                }
                /* Forbid pressing two opposing keys */
                if self.s.io[IO_JOYP] & 1 == 0 {
                    self.s.io[IO_JOYP] |= 2;
                }
                if self.s.io[IO_JOYP] & 4 == 0 {
                    self.s.io[IO_JOYP] |= 8;
                }
            }
            1 => {
                /* Other keys */
                for i in 0..4 {
                    self.s.io[IO_JOYP] |= (!self.get_input(i + 4) as u8) << i;
                }
            }
            _ => {
                for i in 0..4 {
                    self.s.io[IO_JOYP] |= (!(self.get_input(i) || self.get_input(i + 4)) as u8) << i;
                }
            }
        }

        if previous_state & !(self.s.io[IO_JOYP] & 0xF) != 0 {
            if self.s.io[IO_IF] & 0x10 == 0 {
                self.joyp_accessed = true;
                self.s.io[IO_IF] |= 0x10;
            }
        }

        self.s.io[IO_JOYP] |= 0xC0;
    }

    /// GB_set_key_mask (bouncing disabled)
    pub fn set_key_mask(&mut self, mask: u8) {
        for i in 0..8 {
            self.keys[i] = mask & (1 << i) != 0;
        }
        self.inputs_changed = true;
    }

    /// GB_joypad_run
    pub fn joypad_run(&mut self, cycles: u32) {
        if self.joypad_is_stable {
            if self.inputs_changed {
                self.update_joyp();
                self.inputs_changed = false;
            }
            return;
        }
        let mut should_update_joyp = false;
        self.joypad_is_stable = true;
        if self.s.joyp_switching_delay != 0 {
            self.joypad_is_stable = false;
            if self.s.joyp_switching_delay as u32 > cycles {
                self.s.joyp_switching_delay -= cycles as u8;
            } else {
                self.s.joyp_switching_delay = 0;
                self.s.io[IO_JOYP] = (self.s.joyp_switch_value & 0xF0) | (self.s.io[IO_JOYP] & 0x0F);
                should_update_joyp = true;
            }
        }

        if self.inputs_changed || should_update_joyp {
            self.update_joyp();
            self.inputs_changed = false;
        }
    }
}
