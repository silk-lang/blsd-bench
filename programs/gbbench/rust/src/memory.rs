//! Memory map, I/O registers, OAM bug, DMA and HDMA (memory.c).

use crate::gb::*;
use crate::mbc::MbcType;

#[derive(PartialEq, Eq, Clone, Copy)]
enum Bus {
    Main,
    Ram,
    Vram,
}

#[inline]
fn bitwise_glitch(a: u16, b: u16, c: u16) -> u16 {
    ((a ^ c) & (b ^ c)) ^ c
}

#[inline]
fn bitwise_glitch_read(a: u16, b: u16, c: u16) -> u16 {
    b | (a & c)
}

#[inline]
fn bitwise_glitch_read_secondary(a: u16, b: u16, c: u16, d: u16) -> u16 {
    (b & (a | c | d)) | (a & c & d)
}

#[inline]
fn bitwise_glitch_tertiary_read_1(a: u16, b: u16, c: u16, d: u16, e: u16) -> u16 {
    c | (a & b & d & e)
}

#[inline]
fn bitwise_glitch_tertiary_read_2(a: u16, b: u16, c: u16, d: u16, e: u16) -> u16 {
    (c & (a | b | d | e)) | (a & b & d & e)
}

#[inline]
fn bitwise_glitch_tertiary_read_3(_a: u16, b: u16, c: u16, d: u16, e: u16) -> u16 {
    (c & (_a | b | d | e)) | (b & d & e)
}

#[inline]
#[allow(clippy::too_many_arguments)]
fn bitwise_glitch_quaternary_read_dmg(_a: u16, b: u16, c: u16, d: u16, e: u16, f: u16, g: u16, h: u16) -> u16 {
    (e & (h | g | (!d & f) | c | b)) | (c & g & h)
}

impl Gb {
    #[inline]
    fn bus_for_addr(&self, addr: u16) -> Bus {
        if addr < 0x8000 {
            return Bus::Main;
        }
        if addr < 0xA000 {
            return Bus::Vram;
        }
        if addr < 0xC000 {
            return Bus::Main;
        }
        if self.is_cgb {
            Bus::Ram
        } else {
            Bus::Main
        }
    }

    /* 16-bit little-endian views of the OAM block (uint16_t *base in C). */
    #[inline]
    fn oam16(&self, byte_offset: usize) -> u16 {
        self.s.oam[byte_offset] as u16 | ((self.s.oam[byte_offset + 1] as u16) << 8)
    }

    #[inline]
    fn set_oam16(&mut self, byte_offset: usize, value: u16) {
        self.s.oam[byte_offset] = value as u8;
        self.s.oam[byte_offset + 1] = (value >> 8) as u8;
    }

    /// GB_trigger_oam_bug
    pub fn trigger_oam_bug(&mut self, address: u16) {
        if self.is_cgb {
            return;
        }

        if (0xFE00..0xFF00).contains(&address) {
            self.display_sync();
            let row = self.s.accessed_oam_row as usize;
            if self.s.accessed_oam_row != 0xFF && self.s.accessed_oam_row >= 8 {
                let v = bitwise_glitch(self.oam16(row), self.oam16(row - 8), self.oam16(row - 4));
                self.set_oam16(row, v);
                for i in 2..8 {
                    self.s.oam[row + i] = self.s.oam[row - 8 + i];
                }
            }
        }
    }

    fn oam_bug_secondary_read_corruption(&mut self) {
        if self.s.accessed_oam_row < 0x98 {
            let row = self.s.accessed_oam_row as usize;
            let v = bitwise_glitch_read_secondary(
                self.oam16(row - 16),
                self.oam16(row - 8),
                self.oam16(row),
                self.oam16(row - 4),
            );
            self.set_oam16(row - 8, v);
            for i in 0..8 {
                self.s.oam[row - 0x10 + i] = self.s.oam[row - 0x08 + i];
            }
        }
    }

    fn oam_bug_quaternary_read_corruption(&mut self) {
        if self.s.accessed_oam_row < 0x98 {
            let row = self.s.accessed_oam_row as usize;
            let v = bitwise_glitch_quaternary_read_dmg(
                self.oam16(0),
                self.oam16(row),
                self.oam16(row - 4),
                self.oam16(row - 6),
                self.oam16(row - 8),
                self.oam16(row - 14),
                self.oam16(row - 16),
                self.oam16(row - 32),
            );
            self.set_oam16(row - 8, v);
            for i in 0..8 {
                let x = self.s.oam[row - 0x08 + i];
                self.s.oam[row - 0x20 + i] = x;
                self.s.oam[row - 0x10 + i] = x;
            }
        }
    }

    fn oam_bug_tertiary_read_corruption(&mut self, op: fn(u16, u16, u16, u16, u16) -> u16) {
        if self.s.accessed_oam_row < 0x98 {
            let row = self.s.accessed_oam_row as usize;
            let v = op(
                self.oam16(row),
                self.oam16(row - 4),
                self.oam16(row - 8),
                self.oam16(row - 16),
                self.oam16(row - 32),
            );
            self.set_oam16(row - 8, v);
            for i in 0..8 {
                let x = self.s.oam[row - 0x08 + i];
                self.s.oam[row - 0x20 + i] = x;
                self.s.oam[row - 0x10 + i] = x;
            }
        }
    }

    /// GB_trigger_oam_bug_read
    fn trigger_oam_bug_read(&mut self, address: u16) {
        if self.is_cgb {
            return;
        }

        if (0xFE00..0xFF00).contains(&address) {
            if self.s.accessed_oam_row != 0xFF && self.s.accessed_oam_row >= 8 {
                let row = self.s.accessed_oam_row as usize;
                if (row & 0x18) == 0x10 {
                    self.oam_bug_secondary_read_corruption();
                } else if (row & 0x18) == 0x00 {
                    /* DMG-B (not MGB, not SGB2) */
                    if row == 0x40 {
                        self.oam_bug_quaternary_read_corruption();
                    } else if row == 0x20 {
                        self.oam_bug_tertiary_read_corruption(bitwise_glitch_tertiary_read_2);
                    } else if row == 0x60 {
                        self.oam_bug_tertiary_read_corruption(bitwise_glitch_tertiary_read_3);
                    } else {
                        self.oam_bug_tertiary_read_corruption(bitwise_glitch_tertiary_read_1);
                    }
                } else {
                    let v = bitwise_glitch_read(self.oam16(row), self.oam16(row - 8), self.oam16(row - 4));
                    self.set_oam16(row, v);
                    self.set_oam16(row - 8, v);
                }
                for i in 0..8 {
                    self.s.oam[row + i] = self.s.oam[row - 8 + i];
                }
                if row == 0x80 {
                    for i in 0..8 {
                        self.s.oam[i] = self.s.oam[row + i];
                    }
                }
            }
        }
    }

    fn is_addr_in_dma_use(&self, addr: u16) -> bool {
        if !self.is_dma_active() || addr >= 0xFE00 || self.hdma_in_progress {
            return false;
        }
        if self.s.dma_current_dest == 0xFF || self.s.dma_current_dest == 0x0 {
            return false; // Warm up
        }
        if self.s.dma_current_src == addr {
            return false; // Shortcut for DMA access flow
        }
        if self.s.dma_current_src >= 0xE000 && (self.s.dma_current_src & !0x2000) == addr {
            return false;
        }
        if self.is_cgb {
            if addr >= 0xC000 {
                return self.bus_for_addr(self.s.dma_current_src) != Bus::Vram;
            }
            if self.s.dma_current_src >= 0xE000 {
                return self.bus_for_addr(addr) != Bus::Vram;
            }
        }
        self.bus_for_addr(addr) == self.bus_for_addr(self.s.dma_current_src)
    }

    #[inline]
    fn read_rom(&self, addr: u16) -> u8 {
        if addr < 0x100 && !self.s.boot_rom_finished {
            return self.boot_rom[addr as usize];
        }

        if (0x200..0x900).contains(&addr) && self.is_cgb && !self.s.boot_rom_finished {
            return self.boot_rom[addr as usize];
        }

        if self.rom_size == 0 {
            return 0xFF;
        }
        let effective_address = ((addr & 0x3FFF) as u32).wrapping_add((self.mbc.mbc_rom0_bank as u32).wrapping_mul(0x4000));
        self.rom[(effective_address & (self.rom_size - 1)) as usize]
    }

    #[inline]
    fn read_mbc_rom(&self, addr: u16) -> u8 {
        let effective_address = ((addr & 0x3FFF) as u32).wrapping_add((self.mbc.mbc_rom_bank as u32).wrapping_mul(0x4000));
        self.rom[(effective_address & (self.rom_size - 1)) as usize]
    }

    #[inline]
    fn vram_bank_offset(&self) -> usize {
        if self.s.cgb_vram_bank {
            0x2000
        } else {
            0
        }
    }

    fn read_vram(&mut self, mut addr: u16) -> u8 {
        if !self.is_dma_active() {
            /* Prevent syncing from a DMA read. Batching doesn't happen during DMA anyway. */
            self.display_sync();
        } else {
            /* (dma_current_dest & 0xE000) == 0x8000 is always false: dma_current_dest is
               a uint8_t. Kept as in SameBoy. */
            if (self.s.dma_current_dest as u16 & 0xE000) == 0x8000 {
                let v = self.vram[(addr & 0x1FFF) as usize + self.vram_bank_offset()];
                self.s.cpu_vram_bus = v;
                return v;
            }
        }

        if self.s.vram_read_blocked && !self.in_dma_read {
            return 0xFF;
        }
        if self.s.display_state == 22 {
            if !self.is_cgb {
                if addr & 0x1000 != 0 && (self.s.last_tile_data_address & 0x1000) == 0 {
                    addr &= !0x1000; // TODO: verify
                }
            } else if !self.s.cgb_double_speed {
                if addr & 0x1000 != 0 {
                    /* model <= CGB_C case does not apply to CGB-E */
                    addr = self.s.last_tile_index_address;
                } else if self.s.last_tile_data_address & 0x1000 != 0 {
                    /* model >= CGB_E */
                    let ret = self.s.cpu_vram_bus;
                    self.s.cpu_vram_bus = self.vram[(addr & 0x1FFF) as usize + self.vram_bank_offset()];
                    return ret;
                } else {
                    addr = self.s.last_tile_data_address;
                }
            }
        }
        let v = self.vram[(addr & 0x1FFF) as usize + self.vram_bank_offset()];
        self.s.cpu_vram_bus = v;
        v
    }

    fn read_mbc_ram(&mut self, addr: u16) -> u8 {
        if !self.mbc.mbc_ram_enable {
            self.returned_open_bus = true;
            return self.s.data_bus;
        }

        /* No RTC (has_rtc cartridges are unsupported), no camera */

        if self.mbc_ram.is_empty() || self.mbc.mbc_ram_size == 0 {
            self.returned_open_bus = true;
            return self.s.data_bus;
        }

        let mut effective_bank = self.mbc.mbc_ram_bank;
        if self.cart.mbc_type == MbcType::Mbc3 && !self.is_mbc30 {
            effective_bank &= 0x3;
        }
        let index = ((addr & 0x1FFF) as u32).wrapping_add(effective_bank as u32 * 0x2000) & (self.mbc.mbc_ram_size - 1);
        let mut ret = self.mbc_ram[index as usize];
        if self.cart.mbc_type == MbcType::Mbc2 {
            ret |= 0xF0;
        }
        ret
    }

    #[inline]
    fn read_ram(&self, addr: u16) -> u8 {
        self.ram[(addr & 0x0FFF) as usize]
    }

    #[inline]
    fn read_banked_ram(&self, addr: u16) -> u8 {
        self.ram[(addr & 0x0FFF) as usize + self.s.cgb_ram_bank as usize * 0x1000]
    }

    #[inline]
    fn sync_ppu_if_needed(&mut self, register_accessed: u8) {
        match register_accessed as usize {
            IO_IF | IO_LCDC | IO_STAT | IO_SCY | IO_SCX | IO_LY | IO_LYC | IO_DMA | IO_BGP | IO_OBP0 | IO_OBP1
            | IO_WY | IO_WX | IO_HDMA1 | IO_HDMA2 | IO_HDMA3 | IO_HDMA4 | IO_HDMA5 | IO_BGPI | IO_BGPD
            | IO_OBPI | IO_OBPD | IO_OPRI => self.display_sync(),
            _ => {}
        }
    }

    /// GB_read_oam
    pub fn read_oam(&self, addr: u8) -> u8 {
        if addr < 0xA0 {
            return self.s.oam[addr as usize];
        }
        if self.s.model == MODEL_CGB_E {
            return (addr & 0xF0) | (addr >> 4);
        }
        0 /* DMG-B */
    }

    fn read_high_memory(&mut self, addr: u16) -> u8 {
        if addr < 0xFE00 {
            return self.read_banked_ram(addr);
        }

        if addr < 0xFF00 {
            self.display_sync();
            if self.s.oam_write_blocked && !self.is_cgb {
                if !self.disable_oam_corruption {
                    self.trigger_oam_bug_read(addr);
                }
                return 0xFF;
            }

            if self.is_dma_active() && (self.s.dma_current_dest != 0 || self.s.dma_restarting) {
                /* Todo: Does reading from OAM during DMA causes the OAM bug? */
                return 0xFF;
            }

            if self.s.oam_read_blocked {
                if !self.is_cgb && !self.disable_oam_corruption {
                    if addr < 0xFEA0 {
                        let a8 = (addr & 0xF8) as usize;
                        if self.s.accessed_oam_row == 0 {
                            let v = bitwise_glitch_read(self.oam16(0), self.oam16(a8), self.oam16((addr & 0xFE) as usize));
                            self.set_oam16(0, v);
                            self.set_oam16(a8, v);
                            for i in 2..8 {
                                self.s.oam[i] = self.s.oam[a8 + i];
                            }
                        } else if self.s.accessed_oam_row == 0xA0 {
                            let target = ((addr & 7) | 0x98) as usize;
                            let a = self.oam16(0x9C);
                            let b = self.oam16(target & !1);
                            let mut c = self.oam16(a8);
                            match addr & 7 {
                                0 | 1 => {
                                    /* DMG family */
                                    self.set_oam16(target & !1, (a & b) | (a & c) | (b & c));
                                }
                                2 | 3 => {
                                    c = self.oam16((addr & 0xFE) as usize);
                                    self.set_oam16(target & !1, (a & b) | (a & c) | (b & c));
                                }
                                4 | 5 => {}
                                _ => {
                                    self.set_oam16(target & !1, bitwise_glitch_read(a, b, c));
                                }
                            }

                            for i in 0..8 {
                                self.s.oam[a8 + i] = self.s.oam[0x98 + i];
                            }
                        }
                    }
                }
                return 0xFF;
            }

            return self.read_oam(addr as u8);
        }

        if addr < 0xFF80 {
            let reg = (addr & 0xFF) as u8;
            self.sync_ppu_if_needed(reg);
            let reg = reg as usize;
            return match reg {
                IO_IF => self.s.io[IO_IF] | 0xE0,
                IO_TAC => self.s.io[IO_TAC] | 0xF8,
                IO_STAT => self.s.io[IO_STAT] | 0x80,
                IO_OPRI => {
                    if !self.is_cgb {
                        return 0xFF;
                    }
                    self.s.io[IO_OPRI] | 0xFE
                }
                IO_PCM12 => {
                    if !self.is_cgb {
                        return 0xFF;
                    }
                    self.apu_run(true);
                    let a = &self.s.apu;
                    (if a.is_active[1] { a.samples[1] << 4 } else { 0 }) | (if a.is_active[0] { a.samples[0] } else { 0 })
                }
                IO_PCM34 => {
                    if !self.is_cgb {
                        return 0xFF;
                    }
                    self.apu_run(true);
                    let a = &self.s.apu;
                    (if a.is_active[3] { a.samples[3] << 4 } else { 0 }) | (if a.is_active[2] { a.samples[2] } else { 0 })
                }
                IO_JOYP => {
                    self.joyp_accessed = true;
                    self.timing_sync();
                    if self.s.joyp_switching_delay != 0 {
                        return (self.s.io[reg] & !0x30) | (self.s.joyp_switch_value & 0x30);
                    }
                    self.s.io[reg]
                }
                IO_TMA | IO_LCDC | IO_SCY | IO_SCX | IO_LY | IO_LYC | IO_BGP | IO_OBP0 | IO_OBP1 | IO_WY | IO_WX
                | IO_SC | IO_SB | IO_DMA => self.s.io[reg],
                IO_TIMA => {
                    if self.s.tima_reload_state == TIMA_RELOADING {
                        return 0;
                    }
                    self.s.io[IO_TIMA]
                }
                IO_DIV => (self.s.div_counter >> 8) as u8,
                IO_HDMA5 => {
                    if !self.s.cgb_mode {
                        return 0xFF;
                    }
                    (if self.s.hdma_on || self.s.hdma_on_hblank { 0 } else { 0x80 })
                        | (self.s.hdma_steps_left.wrapping_sub(1) & 0x7F)
                }
                IO_SVBK => {
                    if !self.s.cgb_mode {
                        return 0xFF;
                    }
                    self.s.io[IO_SVBK]
                }
                IO_VBK => {
                    if !self.is_cgb {
                        return 0xFF;
                    }
                    self.s.cgb_vram_bank as u8 | !0x1
                }
                IO_BGPI | IO_OBPI => {
                    if !self.is_cgb {
                        return 0xFF;
                    }
                    self.s.io[reg] | 0x40
                }
                IO_BGPD | IO_OBPD => {
                    if !self.s.cgb_mode && self.s.boot_rom_finished {
                        return 0xFF;
                    }
                    if self.s.cgb_palettes_blocked {
                        return 0xFF;
                    }
                    let index_reg = reg - 1;
                    let base = if reg == IO_BGPD { BG_PALETTES } else { OBJ_PALETTES };
                    self.s.oam[base + (self.s.io[index_reg] & 0x3F) as usize]
                }
                IO_KEY1 => {
                    if !self.s.cgb_mode {
                        return 0xFF;
                    }
                    (self.s.io[IO_KEY1] & 0x7F) | (if self.s.cgb_double_speed { 0xFE } else { 0x7E })
                }
                IO_BANK => 0xFE | self.s.boot_rom_finished as u8,
                IO_RP => {
                    if !self.s.cgb_mode {
                        return 0xFF;
                    }
                    /* You will read your own IR LED if it's on. */
                    let mut ret = (self.s.io[IO_RP] & 0xC1) | 0x2E;
                    if self.s.model != MODEL_CGB_E {
                        ret |= 0x10;
                    }
                    if (self.s.io[IO_RP] & 0xC0) == 0xC0 && self.s.effective_ir_input && self.s.model <= MODEL_CGB_E {
                        ret &= !2;
                    }
                    ret
                }
                IO_PSWX | IO_PSWY => {
                    if self.is_cgb {
                        self.s.io[reg]
                    } else {
                        0xFF
                    }
                }
                IO_PSW => {
                    if self.s.cgb_mode {
                        self.s.io[reg]
                    } else {
                        0xFF
                    }
                }
                IO_PGB => {
                    if self.is_cgb {
                        self.s.io[reg] | 0x8F
                    } else {
                        0xFF
                    }
                }
                _ => {
                    if (IO_NR10..=IO_WAV_END).contains(&reg) {
                        return self.apu_read(reg as u8);
                    }
                    0xFF
                }
            };
        }

        if addr == 0xFFFF {
            /* Interrupt Mask */
            return self.s.interrupt_enable;
        }

        /* HRAM */
        self.s.hram[(addr - 0xFF80) as usize]
    }

    #[inline]
    fn read_map(&mut self, addr: u16) -> u8 {
        match addr >> 12 {
            0x0..=0x3 => self.read_rom(addr),
            0x4..=0x7 => self.read_mbc_rom(addr),
            0x8 | 0x9 => self.read_vram(addr),
            0xA | 0xB => self.read_mbc_ram(addr),
            0xC | 0xE => self.read_ram(addr),
            0xD => self.read_banked_ram(addr),
            _ => self.read_high_memory(addr),
        }
    }

    /// GB_read_memory
    pub fn read_memory(&mut self, mut addr: u16) -> u8 {
        if self.is_addr_in_dma_use(addr) {
            if self.is_cgb && self.bus_for_addr(addr) == Bus::Main && self.s.dma_current_src >= 0xE000 {
                /* This is cart specific! Everdrive 7X on a CGB-A or 0 behaves differently. */
                return 0xFF;
            }

            if self.is_cgb && self.bus_for_addr(self.s.dma_current_src) != Bus::Ram && addr >= 0xC000 {
                addr = (self.s.dma_current_src.wrapping_sub(1) & 0x1000) | (addr & 0xFFF) | 0xC000;
            } else if self.is_cgb && self.s.dma_current_src >= 0xE000 && addr >= 0xC000 {
                addr = (self.s.dma_current_src.wrapping_sub(1) & 0x1000) | (addr & 0xFFF) | 0xC000;
            } else {
                addr = self.s.dma_current_src.wrapping_sub(1);
            }
        }
        let data = self.read_map(addr);

        if self.bus_for_addr(addr) == Bus::Main && addr < 0xFF00 {
            if self.returned_open_bus {
                self.returned_open_bus = false;
            } else {
                self.s.data_bus = data;
                self.s.data_bus_decay_countdown = self.data_bus_decay;
            }
        }
        data
    }

    fn write_vram(&mut self, addr: u16, value: u8) {
        self.display_sync();
        if self.s.vram_write_blocked {
            return;
        }
        let i = (addr & 0x1FFF) as usize + self.vram_bank_offset();
        self.vram[i] = value;
    }

    fn write_mbc_ram(&mut self, addr: u16, value: u8) {
        if !self.mbc.mbc_ram_enable {
            return;
        }

        if self.mbc_ram.is_empty() || self.mbc.mbc_ram_size == 0 {
            return;
        }

        let mut effective_bank = self.mbc.mbc_ram_bank;
        if self.cart.mbc_type == MbcType::Mbc3 && !self.is_mbc30 {
            effective_bank &= 0x3;
        }

        let index = ((addr & 0x1FFF) as u32).wrapping_add(effective_bank as u32 * 0x2000) & (self.mbc.mbc_ram_size - 1);
        self.mbc_ram[index as usize] = value;
    }

    #[inline]
    fn write_ram(&mut self, addr: u16, value: u8) {
        self.ram[(addr & 0x0FFF) as usize] = value;
    }

    #[inline]
    fn write_banked_ram(&mut self, addr: u16, value: u8) {
        self.ram[(addr & 0x0FFF) as usize + self.s.cgb_ram_bank as usize * 0x1000] = value;
    }

    #[inline]
    fn write_oam(&mut self, addr: u8, value: u8) {
        if addr < 0xA0 {
            self.s.oam[addr as usize] = value;
        }
        /* CGB-E and DMG-B ignore writes to FEA0-FEFF */
    }

    fn write_high_memory(&mut self, addr: u16, mut value: u8) {
        if addr < 0xFE00 {
            self.write_banked_ram(addr, value);
            return;
        }

        if addr < 0xFF00 {
            self.display_sync();
            if self.s.oam_write_blocked {
                self.trigger_oam_bug(addr);
                return;
            }

            if self.is_dma_active() {
                return;
            }

            if self.is_cgb {
                self.write_oam(addr as u8, value);
                return;
            }

            if addr < 0xFEA0 {
                let a8 = (addr & 0xF8) as usize;
                if self.s.accessed_oam_row == 0xA0 {
                    for i in 0..8usize {
                        if (i & 6) != (addr as usize & 6) {
                            self.s.oam[a8 + i] = self.s.oam[0x98 + i];
                        } else {
                            self.s.oam[a8 + i] = bitwise_glitch(
                                self.s.oam[a8 + i] as u16,
                                self.s.oam[0x9C] as u16,
                                self.s.oam[0x98 + i] as u16,
                            ) as u8;
                        }
                    }
                }

                self.s.oam[(addr & 0xFF) as usize] = value;

                if self.s.accessed_oam_row == 0 {
                    self.s.oam[0] = bitwise_glitch(
                        self.s.oam[0] as u16,
                        self.s.oam[a8] as u16,
                        self.s.oam[(addr & 0xFE) as usize] as u16,
                    ) as u8;
                    self.s.oam[1] = bitwise_glitch(
                        self.s.oam[1] as u16,
                        self.s.oam[a8 + 1] as u16,
                        self.s.oam[((addr & 0xFE) | 1) as usize] as u16,
                    ) as u8;
                    for i in 2..8 {
                        self.s.oam[i] = self.s.oam[a8 + i];
                    }
                }
            } else if self.s.accessed_oam_row == 0 {
                self.s.oam[(addr & 0x7) as usize] = value;
            }
            return;
        }

        if addr < 0xFF80 {
            let reg8 = (addr & 0xFF) as u8;
            self.sync_ppu_if_needed(reg8);
            let reg = reg8 as usize;

            match reg {
                IO_WX => {
                    self.s.io[reg] = value;
                    self.update_wx_glitch();
                }
                IO_IF | IO_SCX | IO_SCY | IO_BGP | IO_OBP0 | IO_OBP1 | IO_SB | IO_PSWX | IO_PSWY | IO_PSW
                | IO_PGB => {
                    self.s.io[reg] = value;
                }
                IO_OPRI => {
                    if (!self.s.boot_rom_finished || (self.s.io[IO_KEY0] & 8) != 0) && self.is_cgb {
                        self.s.io[reg] = value;
                        self.s.object_priority =
                            if value & 1 != 0 { OBJECT_PRIORITY_X } else { OBJECT_PRIORITY_INDEX };
                    } else if self.s.cgb_mode {
                        self.s.io[reg] = value;
                    }
                }
                IO_WY => {
                    self.s.io[reg] = value;
                    self.s.wy_check_scheduled = true;
                }
                IO_LYC => {
                    /* TODO: This hack is disgusting */
                    if self.s.display_state == 29 && self.is_cgb {
                        self.s.ly_for_comparison = 153;
                        self.stat_update();
                        self.s.ly_for_comparison = 0;
                    }

                    self.s.io[reg] = value;

                    if !self.is_cgb
                        || (self.s.display_state != 35
                            && self.s.display_state != 26
                            && self.s.display_state != 15
                            && self.s.display_state != 16)
                    {
                        if self.s.display_state == 14 && self.is_cgb {
                            self.s.ly_for_comparison = 153;
                            self.stat_update();
                            self.s.ly_for_comparison = 0xFFFF;
                        } else {
                            self.stat_update();
                        }
                    }
                }
                IO_TIMA => {
                    if self.s.tima_reload_state != TIMA_RELOADED {
                        self.s.io[IO_TIMA] = value;
                    }
                }
                IO_TMA => {
                    self.s.io[IO_TMA] = value;
                    if self.s.tima_reload_state != TIMA_RUNNING {
                        self.s.io[IO_TIMA] = value;
                    }
                }
                IO_TAC => {
                    let old = self.s.io[IO_TAC];
                    self.emulate_timer_glitch(old, value);
                    self.s.io[IO_TAC] = value;
                }
                IO_LCDC => {
                    if (value & LCDC_ENABLE) != 0 && (self.s.io[IO_LCDC] & LCDC_ENABLE) == 0 {
                        // LCD turned on
                        if !self.s.lcd_disabled_outside_of_vblank && self.s.cycles_since_vblank_callback > 10 * 456 {
                            // Trigger a vblank here so we don't exceed LCDC_PERIOD
                            self.display_vblank(VBLANK_ARTIFICIAL);
                        }

                        self.s.display_cycles = 0;
                        self.s.display_state = 0;
                        self.s.double_speed_alignment = 0;
                        self.s.cycles_for_line = 0;
                        self.s.frame_skip_state = FRAMESKIP_LCD_TURNED_ON;
                        self.timing_sync();
                    } else if (value & LCDC_ENABLE) == 0 && (self.s.io[IO_LCDC] & LCDC_ENABLE) != 0 {
                        /* Sync after turning off LCD */
                        self.s.double_speed_alignment = 0;
                        if self.s.model <= MODEL_CGB_E {
                            self.s.is_odd_frame ^= true;
                        }
                        self.timing_sync();
                        self.lcd_off();
                    }
                    /* Handle disabling objects while already fetching an object */
                    if !self.is_cgb && (self.s.io[IO_LCDC] & LCDC_OBJ_EN) != 0 && (value & LCDC_OBJ_EN) == 0 {
                        if self.s.during_object_fetch {
                            self.s.cycles_for_line =
                                self.s.cycles_for_line.wrapping_add((self.s.display_cycles / 2) as u16);
                            self.s.display_cycles = 0;
                            self.s.object_fetch_aborted = true;
                        }
                    }
                    self.s.io[IO_LCDC] = value;
                    self.s.wy_check_scheduled = true;
                }
                IO_STAT => {
                    self.s.io[IO_STAT] &= 7;
                    self.s.io[IO_STAT] |= value & !7;
                    self.s.io[IO_STAT] |= 0x80;

                    /* Annoying edge timing case */
                    if self.s.cgb_double_speed
                        && self.s.display_state == 8
                        && self.s.oam_search_index == 0
                        && self.s.display_cycles == 0
                        && (value & 0x20) != 0
                    {
                        self.s.mode_for_interrupt = 2;
                        self.stat_update();
                        self.s.mode_for_interrupt = 0xFF;
                    } else {
                        self.stat_update();
                    }
                }
                IO_DIV => {
                    self.during_div_write = true;
                    self.set_internal_div_counter(0);
                    self.during_div_write = false;
                    /* Reset the div state machine */
                    self.s.div_state = 0;
                    self.s.div_cycles = 0;
                }
                IO_JOYP => {
                    if (self.s.io[IO_JOYP] & 0x30) != (value & 0x30) {
                        if !self.is_cgb {
                            if self.s.joyp_switching_delay != 0 {
                                self.s.io[IO_JOYP] =
                                    (self.s.joyp_switch_value & 0xF0) | (self.s.io[IO_JOYP] & 0x0F);
                            }
                            self.s.joyp_switch_value = value;
                            let delay: u8 = match ((self.s.io[IO_JOYP] & 0x30) >> 4) | ((value & 0x30) >> 2) {
                                0x4 => 48,
                                0x6 => 48,
                                0x8 => 24,
                                0x9 => 24,
                                0xC => 48,
                                0xD => 24,
                                0xE => 48,
                                _ => 0,
                            };
                            self.s.joyp_switching_delay = self.s.joyp_switching_delay.max(delay);
                            if self.s.joyp_switching_delay != 0 {
                                value &= self.s.io[IO_JOYP];
                                self.joypad_is_stable = false;
                            }
                        }
                        self.s.io[IO_JOYP] = (value & 0xF0) | (self.s.io[IO_JOYP] & 0x0F);
                        self.update_joyp();
                    }
                }
                IO_BANK => {
                    self.s.boot_rom_finished |= value & 1 != 0;
                }
                IO_KEY0 => {
                    if self.is_cgb && !self.s.boot_rom_finished {
                        self.s.cgb_mode = (value & 0xC) == 0;
                        self.s.io[IO_KEY0] = value;
                    }
                }
                IO_DMA => {
                    self.s.dma_restarting = self.s.dma_current_dest != 0xA1 && self.s.dma_current_dest != 0xA0;
                    self.s.dma_cycles = 0;
                    self.s.dma_cycles_modulo = 2;
                    self.s.dma_current_dest = 0xFF;
                    self.s.dma_current_src = (value as u16) << 8;
                    self.s.io[IO_DMA] = value;
                    self.stat_update();
                }
                IO_SVBK => {
                    if self.s.cgb_mode || (self.is_cgb && !self.s.boot_rom_finished) {
                        self.s.cgb_ram_bank = value & 0x7;
                        if self.s.cgb_ram_bank == 0 {
                            self.s.cgb_ram_bank += 1;
                        }
                        self.s.io[IO_SVBK] = value | !0x7;
                    }
                }
                IO_VBK => {
                    if !self.s.cgb_mode {
                        return;
                    }
                    self.s.cgb_vram_bank = value & 0x1 != 0;
                }
                IO_BGPI | IO_OBPI => {
                    if !self.is_cgb {
                        return;
                    }
                    self.s.io[reg] = value;
                }
                IO_BGPD | IO_OBPD => {
                    if !self.s.cgb_mode && self.s.boot_rom_finished {
                        return;
                    }

                    let index_reg = reg - 1;
                    if self.s.cgb_palettes_blocked {
                        if self.s.io[index_reg] & 0x80 != 0 {
                            self.s.io[index_reg] = self.s.io[index_reg].wrapping_add(1);
                            self.s.io[index_reg] |= 0x80;
                        }
                        return;
                    }
                    let base = if reg == IO_BGPD { BG_PALETTES } else { OBJ_PALETTES };
                    let idx = self.s.io[index_reg] & 0x3F;
                    self.s.oam[base + idx as usize] = value;
                    self.palette_changed(reg == IO_BGPD, idx);
                    if self.s.io[index_reg] & 0x80 != 0 {
                        self.s.io[index_reg] = self.s.io[index_reg].wrapping_add(1);
                        self.s.io[index_reg] |= 0x80;
                    }
                }
                IO_KEY1 => {
                    if !self.s.cgb_mode {
                        return;
                    }
                    self.s.io[IO_KEY1] = value;
                }
                IO_HDMA1 => {
                    if self.s.cgb_mode {
                        self.s.hdma_current_src &= 0xF0;
                        self.s.hdma_current_src |= (value as u16) << 8;
                    }
                    if self.s.hdma_current_src >= 0xE000 {
                        self.s.hdma_current_src |= 0xF000;
                    }
                }
                IO_HDMA2 => {
                    if self.s.cgb_mode {
                        self.s.hdma_current_src &= 0xFF00;
                        self.s.hdma_current_src |= (value & 0xF0) as u16;
                    }
                }
                IO_HDMA3 => {
                    if self.s.cgb_mode {
                        self.s.hdma_current_dest &= 0xF0;
                        self.s.hdma_current_dest |= (value as u16) << 8;
                    }
                }
                IO_HDMA4 => {
                    if self.s.cgb_mode {
                        self.s.hdma_current_dest &= 0xFF00;
                        self.s.hdma_current_dest |= (value & 0xF0) as u16;
                    }
                }
                IO_HDMA5 => {
                    if !self.s.cgb_mode {
                        return;
                    }
                    self.s.hdma_steps_left = (value & 0x7F) + 1;
                    if (value & 0x80) == 0 && self.s.hdma_on_hblank {
                        self.s.hdma_on_hblank = false;
                        return;
                    }
                    self.s.hdma_on = (value & 0x80) == 0;
                    self.s.hdma_on_hblank = (value & 0x80) != 0;
                    if self.s.hdma_on_hblank && (self.s.io[IO_STAT] & 3) == 0 && self.s.display_state != 7 {
                        self.s.hdma_on = true;
                    }
                }
                IO_SC => {
                    self.s.serial_count = 0;
                    if !self.s.cgb_mode {
                        value |= 2;
                    }
                    if self.s.serial_master_clock {
                        self.serial_master_edge();
                    }
                    self.s.io[IO_SC] = value | !0x83;
                    self.s.serial_mask = if self.s.cgb_mode && (value & 2) != 0 { 4 } else { 0x80 };
                    /* No serial_transfer_bit_start_callback */
                }
                IO_RP => {
                    if !self.is_cgb {
                        return;
                    }
                    self.s.io[IO_RP] = value;
                }
                _ => {
                    if (IO_NR10..=IO_WAV_END).contains(&reg) {
                        self.apu_write(reg8, value);
                    }
                }
            }
            return;
        }

        if addr == 0xFFFF {
            self.display_sync();
            /* Interrupt mask */
            self.s.interrupt_enable = value;
            return;
        }

        /* HRAM */
        self.s.hram[(addr - 0xFF80) as usize] = value;
    }

    #[inline]
    fn write_map(&mut self, addr: u16, value: u8) {
        match addr >> 12 {
            0x0..=0x7 => self.write_mbc(addr, value),
            0x8 | 0x9 => self.write_vram(addr, value),
            0xA | 0xB => self.write_mbc_ram(addr, value),
            0xC | 0xE => self.write_ram(addr, value),
            0xD => self.write_banked_ram(addr, value),
            _ => self.write_high_memory(addr, value),
        }
    }

    /// GB_write_memory
    pub fn write_memory(&mut self, mut addr: u16, value: u8) {
        if self.bus_for_addr(addr) == Bus::Main && addr < 0xFF00 {
            self.s.data_bus = value;
            self.s.data_bus_decay_countdown = self.data_bus_decay;
        }

        if self.is_addr_in_dma_use(addr) {
            let oam_write = addr >= 0xFE00;
            if self.is_cgb && self.bus_for_addr(addr) == Bus::Main && self.s.dma_current_src >= 0xE000 {
                /* This is cart specific! Everdrive 7X on a CGB-A or 0 behaves differently. */
                return;
            }

            if self.is_cgb
                && (self.s.dma_current_src < 0xC000 || self.s.dma_current_src >= 0xE000)
                && addr >= 0xC000
            {
                addr = (self.s.dma_current_src.wrapping_sub(1) & 0x1000) | (addr & 0xFFF) | 0xC000;
                self.write_map(addr, value);
                return;
            } else if self.is_cgb && self.s.dma_current_src >= 0xE000 && addr >= 0xC000 {
                addr = (self.s.dma_current_src.wrapping_sub(1) & 0x1000) | (addr & 0xFFF) | 0xC000;
            } else {
                addr = self.s.dma_current_src.wrapping_sub(1);
            }
            if self.is_cgb || addr >= 0xA000 {
                let dest = self.s.dma_current_dest as usize - 1;
                if addr < 0xA000 {
                    self.s.oam[dest] = 0;
                } else if self.s.model < 0x200 {
                    /* model < GB_MODEL_CGB_0 */
                    self.s.oam[dest] &= value;
                } else if self.s.model > MODEL_CGB_E && !oam_write {
                    self.s.oam[dest] = value;
                }
                if self.s.model < MODEL_CGB_E || addr >= 0xA000 {
                    return;
                }
            }
        }
        self.write_map(addr, value);
    }

    /// GB_is_dma_active
    #[inline]
    pub fn is_dma_active(&self) -> bool {
        self.s.dma_current_dest != 0xA1
    }

    /// GB_dma_run
    pub fn dma_run(&mut self) {
        if self.s.dma_current_dest == 0xA1 {
            return;
        }
        if self.s.halted || self.s.stopped {
            return;
        }
        let mut cycles: i32 = self.s.dma_cycles as i32 + self.s.dma_cycles_modulo as i32;
        self.in_dma_read = true;
        while cycles >= 4 {
            cycles -= 4;
            if self.s.dma_current_dest >= 0xA0 {
                self.s.dma_current_dest = self.s.dma_current_dest.wrapping_add(1);
                if self.s.display_state == 8 {
                    self.s.io[IO_STAT] |= 2;
                    self.stat_update();
                }
                break;
            }
            if self.hdma_in_progress
                && (self.s.hdma_steps_left > 1 || (self.s.hdma_current_dest & 0xF) != 0xF)
            {
                self.s.dma_current_dest = self.s.dma_current_dest.wrapping_add(1);
            } else if self.s.dma_current_src < 0xE000 {
                let v = self.read_memory(self.s.dma_current_src);
                let d = self.s.dma_current_dest;
                self.s.oam[d as usize] = v;
                self.s.dma_current_dest = d.wrapping_add(1);
            } else if self.is_cgb {
                let d = self.s.dma_current_dest;
                self.s.oam[d as usize] = 0xFF;
                self.s.dma_current_dest = d.wrapping_add(1);
            } else {
                let v = self.read_memory(self.s.dma_current_src & !0x2000);
                let d = self.s.dma_current_dest;
                self.s.oam[d as usize] = v;
                self.s.dma_current_dest = d.wrapping_add(1);
            }

            /* dma_current_src must be the correct value during GB_read_memory */
            self.s.dma_current_src = self.s.dma_current_src.wrapping_add(1);
            self.s.dma_ppu_vram_conflict = false;
        }
        self.in_dma_read = false;
        self.s.dma_cycles_modulo = cycles as i8;
        self.s.dma_cycles = 0;
    }

    /// GB_hdma_run
    pub fn hdma_run(&mut self) {
        let cycles: u8 = if self.s.cgb_double_speed { 4 } else { 2 };
        self.addr_for_hdma_conflict = 0xFFFF;
        let vram_base: usize = if self.s.cgb_vram_bank { 0x2000 } else { 0 };
        self.hdma_in_progress = true;
        self.advance_cycles(cycles);
        while self.s.hdma_on {
            let mut byte = self.s.data_bus;
            self.addr_for_hdma_conflict = 0xFFFF;

            if self.s.hdma_current_src < 0x8000
                || (self.s.hdma_current_src & 0xE000) == 0xC000
                || (self.s.hdma_current_src & 0xE000) == 0xA000
            {
                byte = self.read_memory(self.s.hdma_current_src);
            }
            if self.is_dma_active() && (self.s.dma_cycles_modulo == 2 || self.s.cgb_double_speed) {
                self.write_oam(self.s.hdma_current_src as u8, byte);
            }
            self.s.hdma_current_src = self.s.hdma_current_src.wrapping_add(1);
            self.advance_cycles(cycles);
            if self.addr_for_hdma_conflict == 0xFFFF {
                let addr = (self.s.hdma_current_dest & 0x1FFF) as usize;
                self.s.hdma_current_dest = self.s.hdma_current_dest.wrapping_add(1);
                self.vram[vram_base + addr] = byte;
                if self.s.vram_write_blocked {
                    self.vram[(vram_base ^ 0x2000) + addr] = byte;
                }
            } else {
                if self.s.model == MODEL_CGB_E || self.s.cgb_double_speed {
                    self.addr_for_hdma_conflict &= 0x1FFF;
                    let addr = (self.s.hdma_current_dest & self.addr_for_hdma_conflict & 0x1FFF) as usize;
                    self.vram[vram_base + addr] = byte;
                    if self.s.vram_write_blocked {
                        self.vram[(vram_base ^ 0x2000) + addr] = byte;
                    }
                }
                self.s.hdma_current_dest = self.s.hdma_current_dest.wrapping_add(1);
            }

            if (self.s.hdma_current_dest & 0xF) == 0 {
                self.s.hdma_steps_left = self.s.hdma_steps_left.wrapping_sub(1);
                if self.s.hdma_steps_left == 0 || self.s.hdma_current_dest == 0 {
                    self.s.hdma_on = false;
                    self.s.hdma_on_hblank = false;
                } else if self.s.hdma_on_hblank {
                    self.s.hdma_on = false;
                }
            }
        }
        self.hdma_in_progress = false;
        if !self.s.cgb_double_speed {
            self.advance_cycles(2);
        }
    }
}
