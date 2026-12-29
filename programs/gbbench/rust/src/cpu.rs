//! SM83 CPU core (sm83_cpu.c).

use crate::gb::*;

#[derive(Clone, Copy, PartialEq, Eq)]
enum Conflict {
    ReadOld,
    ReadNew,
    WriteCpu,
    StatCgb,
    StatDmg,
    PaletteDmg,
    PaletteCgb,
    DmgLcdc,
    WxDmg,
    LcdcCgb,
    LcdcCgbDouble,
    StatCgbDouble,
    Nr10CgbDouble,
    ScxDmgAndCgbDouble,
}

const fn make_cgb_conflict_map() -> [Conflict; 0x80] {
    let mut m = [Conflict::ReadOld; 0x80];
    m[IO_LCDC] = Conflict::LcdcCgb;
    m[IO_IF] = Conflict::WriteCpu;
    m[IO_LYC] = Conflict::WriteCpu;
    m[IO_WY] = Conflict::ReadOld;
    m[IO_STAT] = Conflict::StatCgb;
    m[IO_BGP] = Conflict::PaletteCgb;
    m[IO_OBP0] = Conflict::PaletteCgb;
    m[IO_OBP1] = Conflict::PaletteCgb;
    m[IO_SCX] = Conflict::ReadOld;
    m[IO_WX] = Conflict::WriteCpu;
    m
}

const fn make_cgb_double_conflict_map() -> [Conflict; 0x80] {
    let mut m = [Conflict::ReadOld; 0x80];
    m[IO_LCDC] = Conflict::LcdcCgbDouble;
    m[IO_IF] = Conflict::WriteCpu;
    m[IO_LYC] = Conflict::ReadOld;
    m[IO_WY] = Conflict::ReadOld;
    m[IO_STAT] = Conflict::StatCgbDouble;
    m[IO_NR10] = Conflict::Nr10CgbDouble;
    m[IO_SCX] = Conflict::ScxDmgAndCgbDouble;
    m[IO_WX] = Conflict::ReadOld;
    m
}

const fn make_dmg_conflict_map() -> [Conflict; 0x80] {
    let mut m = [Conflict::ReadOld; 0x80];
    m[IO_IF] = Conflict::WriteCpu;
    m[IO_LYC] = Conflict::ReadOld;
    m[IO_LCDC] = Conflict::DmgLcdc;
    m[IO_SCY] = Conflict::ReadNew;
    m[IO_STAT] = Conflict::StatDmg;
    m[IO_BGP] = Conflict::PaletteDmg;
    m[IO_OBP0] = Conflict::PaletteDmg;
    m[IO_OBP1] = Conflict::PaletteDmg;
    m[IO_WY] = Conflict::ReadOld;
    m[IO_WX] = Conflict::WxDmg;
    m[IO_SCX] = Conflict::ScxDmgAndCgbDouble;
    m
}

static CGB_CONFLICT_MAP: [Conflict; 0x80] = make_cgb_conflict_map();
static CGB_DOUBLE_CONFLICT_MAP: [Conflict; 0x80] = make_cgb_double_conflict_map();
static DMG_CONFLICT_MAP: [Conflict; 0x80] = make_dmg_conflict_map();

/* 8-bit register views: index as in the opcode encoding
   (0=B 1=C 2=D 3=E 4=H 5=L 7=A). */
macro_rules! hi {
    ($gb:expr, $r:expr) => {
        ($gb.s.regs[$r] >> 8) as u8
    };
}
macro_rules! lo {
    ($gb:expr, $r:expr) => {
        $gb.s.regs[$r] as u8
    };
}
macro_rules! set_hi {
    ($gb:expr, $r:expr, $v:expr) => {{
        let v: u8 = $v;
        $gb.s.regs[$r] = ($gb.s.regs[$r] & 0xFF) | ((v as u16) << 8);
    }};
}
macro_rules! set_lo {
    ($gb:expr, $r:expr, $v:expr) => {{
        let v: u8 = $v;
        $gb.s.regs[$r] = ($gb.s.regs[$r] & 0xFF00) | v as u16;
    }};
}

impl Gb {
    #[inline]
    fn cycle_read(&mut self, addr: u16) -> u8 {
        if self.pending_cycles != 0 {
            self.advance_cycles(self.pending_cycles as u8);
        }
        self.s.address_bus = addr;
        let ret = self.read_memory(addr);
        self.pending_cycles = 4;
        ret
    }

    fn cycle_write_if(&mut self, value: u8) -> u8 {
        self.advance_cycles(self.pending_cycles as u8);
        self.s.address_bus = 0xFF00 + IO_IF as u16;
        let old = self.s.io[IO_IF] & 0x1F;
        self.write_memory(0xFF00 + IO_IF as u16, value);
        self.pending_cycles = 4;
        old
    }

    fn cycle_write(&mut self, addr: u16, value: u8) {
        let mut conflict = Conflict::ReadOld;
        if (addr & 0xFF80) == 0xFF00 {
            let map = if self.is_cgb {
                if self.s.cgb_double_speed {
                    &CGB_DOUBLE_CONFLICT_MAP
                } else {
                    &CGB_CONFLICT_MAP
                }
            } else {
                &DMG_CONFLICT_MAP
            };
            conflict = map[(addr & 0x7F) as usize];
        }
        match conflict {
            Conflict::ReadOld => {
                self.advance_cycles(self.pending_cycles as u8);
                self.write_memory(addr, value);
                self.pending_cycles = 4;
            }
            Conflict::ReadNew => {
                self.advance_cycles(self.pending_cycles.wrapping_sub(1) as u8);
                self.write_memory(addr, value);
                self.pending_cycles = 5;
            }
            Conflict::WriteCpu => {
                self.advance_cycles(self.pending_cycles.wrapping_add(1) as u8);
                self.write_memory(addr, value);
                self.pending_cycles = 3;
            }
            Conflict::StatDmg => {
                self.advance_cycles(self.pending_cycles as u8);
                self.display_sync();
                if self.s.display_state == 7 && (self.s.io[IO_STAT] & 0x28) == 0x08 {
                    self.write_memory(addr, !0x20u8);
                } else {
                    self.write_memory(addr, 0xFF);
                }
                self.advance_cycles(1);
                self.write_memory(addr, value);
                self.pending_cycles = 3;
            }
            Conflict::StatCgb => {
                let old_value = self.s.io[IO_STAT];
                self.advance_cycles(self.pending_cycles as u8);
                self.write_memory(addr, (old_value & 0x40) | (value & !0x40));
                self.advance_cycles(1);
                self.write_memory(addr, value);
                self.pending_cycles = 3;
            }
            Conflict::StatCgbDouble => {
                let old_value = self.s.io[IO_STAT];
                self.advance_cycles(self.pending_cycles as u8);
                self.write_memory(addr, (value & !8) | (old_value & 8));
                self.advance_cycles(1);
                self.write_memory(addr, value);
                self.pending_cycles = 3;
            }
            Conflict::PaletteDmg => {
                self.advance_cycles(self.pending_cycles.wrapping_sub(2) as u8);
                let old_value = self.read_memory(addr);
                self.write_memory(addr, value | old_value);
                self.advance_cycles(1);
                self.write_memory(addr, value);
                self.pending_cycles = 5;
            }
            Conflict::PaletteCgb => {
                if self.s.model >= MODEL_CGB_D {
                    self.advance_cycles(self.pending_cycles.wrapping_sub(2) as u8);
                    self.write_memory(addr, value);
                    self.pending_cycles = 6;
                } else {
                    self.advance_cycles(self.pending_cycles.wrapping_sub(1) as u8);
                    self.write_memory(addr, value);
                    self.pending_cycles = 5;
                }
            }
            Conflict::DmgLcdc => {
                let mut old_value = self.read_memory(addr);
                self.advance_cycles(self.pending_cycles.wrapping_sub(2) as u8);
                self.display_sync();
                /* model is never MGB here */
                if self.s.position_in_line == 0 && (value & LCDC_OBJ_EN) == 0 {
                    old_value &= !LCDC_OBJ_EN;
                } else if self.s.during_object_fetch && (value & LCDC_OBJ_EN) == 0 {
                    old_value &= !LCDC_OBJ_EN;
                }

                self.write_memory(addr, old_value | (value & LCDC_BG_EN));
                self.advance_cycles(1);
                self.write_memory(addr, value);

                if (old_value & LCDC_WIN_ENABLE) != 0
                    && (value & LCDC_WIN_ENABLE) == 0
                    && self.s.window_is_being_fetched
                {
                    self.s.disable_window_pixel_insertion_glitch = true;
                }
                self.pending_cycles = 5;
            }
            Conflict::WxDmg => {
                self.advance_cycles(self.pending_cycles as u8);
                self.write_memory(addr, value);
                self.wx_just_changed = true;
                self.advance_cycles(1);
                self.wx_just_changed = false;
                self.pending_cycles = 3;
            }
            Conflict::LcdcCgb => {
                let old = self.s.io[IO_LCDC];
                if ((!value & old) & LCDC_TILE_SEL) != 0 {
                    self.advance_cycles(self.pending_cycles as u8);
                    self.write_memory(addr, value);
                    self.tile_sel_glitch = true;
                    self.advance_cycles(1);
                    self.tile_sel_glitch = false;
                    self.pending_cycles = 3;
                } else {
                    self.advance_cycles(self.pending_cycles as u8);
                    self.write_memory(addr, value);
                    self.pending_cycles = 4;
                }
            }
            Conflict::LcdcCgbDouble => {
                let old = self.s.io[IO_LCDC];
                self.advance_cycles(self.pending_cycles.wrapping_sub(2) as u8);
                self.write_memory(
                    addr,
                    (value & !(LCDC_BG_EN | LCDC_ENABLE)) | (old & (LCDC_BG_EN | LCDC_ENABLE)),
                );
                self.tile_sel_glitch = ((value ^ old) & LCDC_TILE_SEL) != 0;
                self.advance_cycles(2);
                self.tile_sel_glitch = false;
                self.write_memory(addr, value);
                self.pending_cycles = 4;
            }
            Conflict::ScxDmgAndCgbDouble => {
                self.advance_cycles(self.pending_cycles.wrapping_sub(2) as u8);
                self.write_memory(addr, value);
                self.pending_cycles = 6;
            }
            Conflict::Nr10CgbDouble => {
                self.advance_cycles(self.pending_cycles.wrapping_sub(1) as u8);
                self.apu_output.square_sweep_disable_stepping =
                    self.s.model <= MODEL_CGB_C && (value & 7) == 0;
                self.advance_cycles(1);
                self.apu_output.square_sweep_disable_stepping = false;
                self.write_memory(addr, value);
                self.pending_cycles = 4;
            }
        }
        self.s.address_bus = addr;
    }

    #[inline]
    fn cycle_no_access(&mut self) {
        self.pending_cycles += 4;
    }

    #[inline]
    fn cycle_oam_bug(&mut self, register_id: usize) {
        if self.pending_cycles != 0 {
            self.advance_cycles(self.pending_cycles as u8);
        }
        self.s.address_bus = self.s.regs[register_id];
        self.trigger_oam_bug(self.s.regs[register_id]);
        self.pending_cycles = 4;
    }

    #[inline]
    fn flush_pending_cycles(&mut self) {
        if self.pending_cycles != 0 {
            self.advance_cycles(self.pending_cycles as u8);
        }
        self.pending_cycles = 0;
    }

    #[inline]
    fn pc_inc(&mut self) -> u16 {
        let pc = self.s.regs[REG_PC];
        self.s.regs[REG_PC] = pc.wrapping_add(1);
        pc
    }

    #[inline]
    fn read_pc(&mut self) -> u8 {
        let pc = self.pc_inc();
        self.cycle_read(pc)
    }

    #[inline]
    fn sp_dec(&mut self) -> u16 {
        self.s.regs[REG_SP] = self.s.regs[REG_SP].wrapping_sub(1);
        self.s.regs[REG_SP]
    }

    #[inline]
    fn sp_inc(&mut self) -> u16 {
        let sp = self.s.regs[REG_SP];
        self.s.regs[REG_SP] = sp.wrapping_add(1);
        sp
    }

    #[inline]
    fn a(&self) -> u8 {
        (self.s.regs[REG_AF] >> 8) as u8
    }

    #[inline]
    fn hl(&self) -> u16 {
        self.s.regs[REG_HL]
    }

    fn ill(&mut self) {
        self.s.interrupt_enable = 0;
        self.s.halted = true;
    }

    fn enter_stop_mode(&mut self) {
        self.write_memory(0xFF00 + IO_DIV as u16, 0);
        if !self.s.ime {
            self.s.div_cycles = -4;
        }
        self.s.stopped = true;
        self.s.allow_hdma_on_wake = (self.s.io[IO_STAT] & 3) != 0;
        self.s.oam_ppu_blocked = !self.s.oam_read_blocked;
        self.s.vram_ppu_blocked = !self.s.vram_read_blocked;
        self.s.cgb_palettes_ppu_blocked = !self.s.cgb_palettes_blocked;
    }

    fn leave_stop_mode(&mut self) {
        self.s.stopped = false;
        if self.s.hdma_on_hblank && (self.s.io[IO_STAT] & 3) == 0 && self.s.allow_hdma_on_wake {
            self.s.hdma_on = true;
        }
        self.s.dma_cycles = 4;
        self.dma_run();
        self.s.oam_ppu_blocked = false;
        self.s.vram_ppu_blocked = false;
        self.s.cgb_palettes_ppu_blocked = false;
    }

    fn stop(&mut self) {
        self.flush_pending_cycles();
        let pc = self.s.regs[REG_PC];
        self.read_memory(pc);
        if (self.s.io[IO_JOYP] & 0x30) != 0x30 {
            self.joyp_accessed = true;
        }
        let exit_by_joyp = (self.s.io[IO_JOYP] & 0xF) != 0xF;
        let speed_switch = (self.s.io[IO_KEY1] & 0x1) != 0 && !exit_by_joyp;
        let immediate_exit = speed_switch || exit_by_joyp;
        let interrupt_pending = (self.s.interrupt_enable & self.s.io[IO_IF] & 0x1F) != 0;
        if !exit_by_joyp {
            if !immediate_exit {
                self.dma_run();
            }
            self.enter_stop_mode();
        }

        if !interrupt_pending {
            self.read_pc();
        }

        if speed_switch {
            self.flush_pending_cycles();

            if (self.s.io[IO_LCDC] & LCDC_ENABLE) != 0 && self.s.cgb_double_speed {
                if (self.s.double_speed_alignment & 7) != 0 {
                    self.s.speed_switch_freeze = 2;
                }
            }

            if self.s.cgb_double_speed {
                self.s.cgb_double_speed = false;
            } else {
                self.s.speed_switch_countdown = 6;
                self.s.speed_switch_freeze = 1;
            }

            if !interrupt_pending {
                self.s.speed_switch_halt_countdown = 0x20008;
                self.s.speed_switch_freeze = 5;
            }

            self.s.io[IO_KEY1] = 0;
        }

        if immediate_exit {
            self.leave_stop_mode();
            if !interrupt_pending {
                self.dma_run();
                self.s.halted = true;
                self.s.just_halted = true;
                self.s.allow_hdma_on_wake = (self.s.io[IO_STAT] & 3) != 0;
            } else {
                self.s.speed_switch_halt_countdown = 0;
            }
        }
    }

    fn ld_rr_d16(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        let mut value = self.read_pc() as u16;
        value |= (self.read_pc() as u16) << 8;
        self.s.regs[register_id] = value;
    }

    fn ld_drr_a(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        let a = self.a();
        self.cycle_write(self.s.regs[register_id], a);
    }

    fn inc_rr(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        self.cycle_oam_bug(register_id);
        self.s.regs[register_id] = self.s.regs[register_id].wrapping_add(1);
    }

    fn inc_hr(&mut self, opcode: u8) {
        let register_id = (((opcode >> 4) + 1) & 0x03) as usize;
        self.s.regs[register_id] = self.s.regs[register_id].wrapping_add(0x100);
        self.s.regs[REG_AF] &= !(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
        if (self.s.regs[register_id] & 0x0F00) == 0 {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (self.s.regs[register_id] & 0xFF00) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn dec_hr(&mut self, opcode: u8) {
        let register_id = (((opcode >> 4) + 1) & 0x03) as usize;
        self.s.regs[register_id] = self.s.regs[register_id].wrapping_sub(0x100);
        self.s.regs[REG_AF] &= !(ZERO_FLAG | HALF_CARRY_FLAG);
        self.s.regs[REG_AF] |= SUBTRACT_FLAG;
        if (self.s.regs[register_id] & 0x0F00) == 0xF00 {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (self.s.regs[register_id] & 0xFF00) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn ld_hr_d8(&mut self, opcode: u8) {
        let register_id = (((opcode >> 4) + 1) & 0x03) as usize;
        self.s.regs[register_id] &= 0xFF;
        let v = self.read_pc() as u16;
        self.s.regs[register_id] |= v << 8;
    }

    fn rlca(&mut self) {
        let carry = (self.s.regs[REG_AF] & 0x8000) != 0;
        self.s.regs[REG_AF] = (self.s.regs[REG_AF] & 0xFF00) << 1;
        if carry {
            self.s.regs[REG_AF] |= CARRY_FLAG | 0x0100;
        }
    }

    fn rla(&mut self) {
        let bit7 = (self.s.regs[REG_AF] & 0x8000) != 0;
        let carry = (self.s.regs[REG_AF] & CARRY_FLAG) != 0;
        self.s.regs[REG_AF] = (self.s.regs[REG_AF] & 0xFF00) << 1;
        if carry {
            self.s.regs[REG_AF] |= 0x0100;
        }
        if bit7 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn ld_da16_sp(&mut self) {
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        let sp = self.s.regs[REG_SP];
        self.cycle_write(addr, sp as u8);
        self.cycle_write(addr.wrapping_add(1), (sp >> 8) as u8);
    }

    fn add_hl_rr(&mut self, opcode: u8) {
        let hl = self.s.regs[REG_HL];
        self.cycle_no_access();
        let register_id = ((opcode >> 4) + 1) as usize;
        let rr = self.s.regs[register_id];
        self.s.regs[REG_HL] = hl.wrapping_add(rr);
        self.s.regs[REG_AF] &= !(SUBTRACT_FLAG | CARRY_FLAG | HALF_CARRY_FLAG);
        if (((hl & 0xFFF) + (rr & 0xFFF)) & 0x1000) != 0 {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if ((hl as u32 + rr as u32) & 0x10000) != 0 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn ld_a_drr(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        self.s.regs[REG_AF] &= 0xFF;
        let v = self.cycle_read(self.s.regs[register_id]) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn dec_rr(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        self.cycle_oam_bug(register_id);
        self.s.regs[register_id] = self.s.regs[register_id].wrapping_sub(1);
    }

    fn inc_lr(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        let value = (self.s.regs[register_id] as u8).wrapping_add(1);
        self.s.regs[register_id] = (self.s.regs[register_id] & 0xFF00) | value as u16;
        self.s.regs[REG_AF] &= !(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
        if (self.s.regs[register_id] & 0x0F) == 0 {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (self.s.regs[register_id] & 0xFF) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn dec_lr(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        let value = (self.s.regs[register_id] as u8).wrapping_sub(1);
        self.s.regs[register_id] = (self.s.regs[register_id] & 0xFF00) | value as u16;
        self.s.regs[REG_AF] &= !(ZERO_FLAG | HALF_CARRY_FLAG);
        self.s.regs[REG_AF] |= SUBTRACT_FLAG;
        if (self.s.regs[register_id] & 0x0F) == 0xF {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (self.s.regs[register_id] & 0xFF) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn ld_lr_d8(&mut self, opcode: u8) {
        let register_id = ((opcode >> 4) + 1) as usize;
        self.s.regs[register_id] &= 0xFF00;
        let v = self.read_pc() as u16;
        self.s.regs[register_id] |= v;
    }

    fn rrca(&mut self) {
        let carry = (self.s.regs[REG_AF] & 0x100) != 0;
        self.s.regs[REG_AF] = (self.s.regs[REG_AF] >> 1) & 0xFF00;
        if carry {
            self.s.regs[REG_AF] |= CARRY_FLAG | 0x8000;
        }
    }

    fn rra(&mut self) {
        let bit1 = (self.s.regs[REG_AF] & 0x0100) != 0;
        let carry = (self.s.regs[REG_AF] & CARRY_FLAG) != 0;
        self.s.regs[REG_AF] = (self.s.regs[REG_AF] >> 1) & 0xFF00;
        if carry {
            self.s.regs[REG_AF] |= 0x8000;
        }
        if bit1 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn jr_r8(&mut self) {
        let offset = self.read_pc() as i8;
        self.cycle_oam_bug(REG_PC);
        self.s.regs[REG_PC] = self.s.regs[REG_PC].wrapping_add(offset as i16 as u16);
    }

    #[inline]
    fn condition_code(&self, opcode: u8) -> bool {
        let af = self.s.regs[REG_AF];
        match (opcode >> 3) & 0x3 {
            0 => (af & ZERO_FLAG) == 0,
            1 => (af & ZERO_FLAG) != 0,
            2 => (af & CARRY_FLAG) == 0,
            _ => (af & CARRY_FLAG) != 0,
        }
    }

    fn jr_cc_r8(&mut self, opcode: u8) {
        let offset = self.read_pc() as i8;
        if self.condition_code(opcode) {
            self.s.regs[REG_PC] = self.s.regs[REG_PC].wrapping_add(offset as i16 as u16);
            self.cycle_oam_bug(REG_PC);
        }
    }

    fn daa(&mut self) {
        let mut result: i16 = (self.s.regs[REG_AF] >> 8) as i16;
        self.s.regs[REG_AF] &= !(0xFF00 | ZERO_FLAG);
        let af = self.s.regs[REG_AF];
        if (af & SUBTRACT_FLAG) != 0 {
            if (af & HALF_CARRY_FLAG) != 0 {
                result = (result - 0x06) & 0xFF;
            }
            if (af & CARRY_FLAG) != 0 {
                result -= 0x60;
            }
        } else {
            if (af & HALF_CARRY_FLAG) != 0 || (result & 0x0F) > 0x09 {
                result += 0x06;
            }
            if (af & CARRY_FLAG) != 0 || result > 0x9F {
                result += 0x60;
            }
        }
        if (result & 0xFF) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (result & 0x100) == 0x100 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        self.s.regs[REG_AF] &= !HALF_CARRY_FLAG;
        self.s.regs[REG_AF] |= (result as u16) << 8;
    }

    fn cpl(&mut self) {
        self.s.regs[REG_AF] ^= 0xFF00;
        self.s.regs[REG_AF] |= HALF_CARRY_FLAG | SUBTRACT_FLAG;
    }

    fn scf(&mut self) {
        self.s.regs[REG_AF] |= CARRY_FLAG;
        self.s.regs[REG_AF] &= !(HALF_CARRY_FLAG | SUBTRACT_FLAG);
    }

    fn ccf(&mut self) {
        self.s.regs[REG_AF] ^= CARRY_FLAG;
        self.s.regs[REG_AF] &= !(HALF_CARRY_FLAG | SUBTRACT_FLAG);
    }

    fn ld_dhli_a(&mut self) {
        let hl = self.s.regs[REG_HL];
        self.s.regs[REG_HL] = hl.wrapping_add(1);
        let a = self.a();
        self.cycle_write(hl, a);
    }

    fn ld_dhld_a(&mut self) {
        let hl = self.s.regs[REG_HL];
        self.s.regs[REG_HL] = hl.wrapping_sub(1);
        let a = self.a();
        self.cycle_write(hl, a);
    }

    fn ld_a_dhli(&mut self) {
        self.s.regs[REG_AF] &= 0xFF;
        let hl = self.s.regs[REG_HL];
        self.s.regs[REG_HL] = hl.wrapping_add(1);
        let v = self.cycle_read(hl) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn ld_a_dhld(&mut self) {
        self.s.regs[REG_AF] &= 0xFF;
        let hl = self.s.regs[REG_HL];
        self.s.regs[REG_HL] = hl.wrapping_sub(1);
        let v = self.cycle_read(hl) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn inc_dhl(&mut self) {
        let value = self.cycle_read(self.hl()).wrapping_add(1);
        self.cycle_write(self.hl(), value);
        self.s.regs[REG_AF] &= !(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
        if (value & 0x0F) == 0 {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn dec_dhl(&mut self) {
        let value = self.cycle_read(self.hl()).wrapping_sub(1);
        self.cycle_write(self.hl(), value);
        self.s.regs[REG_AF] &= !(ZERO_FLAG | HALF_CARRY_FLAG);
        self.s.regs[REG_AF] |= SUBTRACT_FLAG;
        if (value & 0x0F) == 0x0F {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn ld_dhl_d8(&mut self) {
        let data = self.read_pc();
        self.cycle_write(self.hl(), data);
    }

    #[inline]
    fn get_src_value(&mut self, opcode: u8) -> u8 {
        let src_register_id = (((opcode >> 1).wrapping_add(1)) & 3) as usize;
        let src_low = (opcode & 1) != 0;
        if src_register_id == REG_AF {
            if src_low {
                return self.a();
            }
            return self.cycle_read(self.hl());
        }
        if src_low {
            return self.s.regs[src_register_id] as u8;
        }
        (self.s.regs[src_register_id] >> 8) as u8
    }

    #[inline]
    fn set_src_value(&mut self, opcode: u8, value: u8) {
        let src_register_id = (((opcode >> 1).wrapping_add(1)) & 3) as usize;
        let src_low = (opcode & 1) != 0;
        if src_register_id == REG_AF {
            if src_low {
                self.s.regs[REG_AF] &= 0xFF;
                self.s.regs[REG_AF] |= (value as u16) << 8;
            } else {
                self.cycle_write(self.hl(), value);
            }
        } else if src_low {
            self.s.regs[src_register_id] &= 0xFF00;
            self.s.regs[src_register_id] |= value as u16;
        } else {
            self.s.regs[src_register_id] &= 0xFF;
            self.s.regs[src_register_id] |= (value as u16) << 8;
        }
    }

    #[inline]
    fn alu_add(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] = (a.wrapping_add(value) as u16) << 8;
        if a.wrapping_add(value) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) + (value & 0xF) > 0x0F {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if a as u32 + value as u32 > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    /// adc_a_r: zero flag from the truncated 8-bit result.
    #[inline]
    fn adc_a_r(&mut self, value: u8) {
        let a = self.a();
        let carry = ((self.s.regs[REG_AF] & CARRY_FLAG) != 0) as u8;
        self.s.regs[REG_AF] = ((a as u32 + value as u32 + carry as u32) << 8) as u16;
        if a.wrapping_add(value).wrapping_add(carry) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) + (value & 0xF) + carry > 0x0F {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if a as u32 + value as u32 + carry as u32 > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    /// adc_a_d8: zero flag from `af == 0` (the 16-bit value).
    #[inline]
    fn adc_a_d8(&mut self, value: u8) {
        let a = self.a();
        let carry = ((self.s.regs[REG_AF] & CARRY_FLAG) != 0) as u8;
        self.s.regs[REG_AF] = ((a as u32 + value as u32 + carry as u32) << 8) as u16;
        if self.s.regs[REG_AF] == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) + (value & 0xF) + carry > 0x0F {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if a as u32 + value as u32 + carry as u32 > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    #[inline]
    fn alu_sub(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] = ((a.wrapping_sub(value) as u16) << 8) | SUBTRACT_FLAG;
        if a == value {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) < (value & 0xF) {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if a < value {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    #[inline]
    fn alu_sbc(&mut self, value: u8) {
        let a = self.a();
        let carry = ((self.s.regs[REG_AF] & CARRY_FLAG) != 0) as u8;
        let r = a.wrapping_sub(value).wrapping_sub(carry);
        self.s.regs[REG_AF] = ((r as u16) << 8) | SUBTRACT_FLAG;
        if r == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) < (value & 0xF) + carry {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (a as u32).wrapping_sub(value as u32).wrapping_sub(carry as u32) > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    #[inline]
    fn alu_and(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] = (((a & value) as u16) << 8) | HALF_CARRY_FLAG;
        if (a & value) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    #[inline]
    fn alu_xor(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] = ((a ^ value) as u16) << 8;
        if (a ^ value) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    #[inline]
    fn alu_or(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] = ((a | value) as u16) << 8;
        if (a | value) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    #[inline]
    fn alu_cp(&mut self, value: u8) {
        let a = self.a();
        self.s.regs[REG_AF] &= 0xFF00;
        self.s.regs[REG_AF] |= SUBTRACT_FLAG;
        if a == value {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
        if (a & 0xF) < (value & 0xF) {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if a < value {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn halt(&mut self) {
        let pc = self.s.regs[REG_PC];
        self.cycle_read(pc);
        self.pending_cycles = 0;

        if (self.s.interrupt_enable & self.s.io[IO_IF] & 0x1F) != 0 {
            if self.s.ime {
                self.s.halted = false;
                self.s.regs[REG_PC] = self.s.regs[REG_PC].wrapping_sub(1);
            } else {
                self.s.halted = false;
                self.s.halt_bug = true;
            }
        } else {
            self.s.halted = true;
            self.s.allow_hdma_on_wake = (self.s.io[IO_STAT] & 3) != 0;
        }
        self.s.just_halted = true;
    }

    fn pop_rr(&mut self, opcode: u8) {
        let register_id = (((opcode >> 4) + 1) & 3) as usize;
        let sp = self.sp_inc();
        self.s.regs[register_id] = self.cycle_read(sp) as u16;
        let sp = self.sp_inc();
        let v = self.cycle_read(sp) as u16;
        self.s.regs[register_id] |= v << 8;
        self.s.regs[REG_AF] &= 0xFFF0;
    }

    fn jp_cc_a16(&mut self, opcode: u8) {
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        if self.condition_code(opcode) {
            self.cycle_no_access();
            self.s.regs[REG_PC] = addr;
        }
    }

    fn jp_a16(&mut self) {
        let pc = self.s.regs[REG_PC];
        let mut addr = self.cycle_read(pc) as u16;
        addr |= (self.cycle_read(pc.wrapping_add(1)) as u16) << 8;
        self.cycle_no_access();
        self.s.regs[REG_PC] = addr;
    }

    fn push_pc(&mut self) {
        let pc = self.s.regs[REG_PC];
        let sp = self.sp_dec();
        self.cycle_write(sp, (pc >> 8) as u8);
        let pc = self.s.regs[REG_PC];
        let sp = self.sp_dec();
        self.cycle_write(sp, pc as u8);
    }

    fn call_cc_a16(&mut self, opcode: u8) {
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        if self.condition_code(opcode) {
            self.cycle_oam_bug(REG_SP);
            self.push_pc();
            self.s.regs[REG_PC] = addr;
        }
    }

    fn push_rr(&mut self, opcode: u8) {
        self.cycle_oam_bug(REG_SP);
        let register_id = (((opcode >> 4) + 1) & 3) as usize;
        let sp = self.sp_dec();
        self.cycle_write(sp, (self.s.regs[register_id] >> 8) as u8);
        let sp = self.sp_dec();
        self.cycle_write(sp, self.s.regs[register_id] as u8);
    }

    fn rst(&mut self, opcode: u8) {
        self.cycle_oam_bug(REG_SP);
        self.push_pc();
        self.s.regs[REG_PC] = (opcode ^ 0xC7) as u16;
    }

    fn ret(&mut self) {
        let sp = self.sp_inc();
        self.s.regs[REG_PC] = self.cycle_read(sp) as u16;
        let sp = self.sp_inc();
        let v = self.cycle_read(sp) as u16;
        self.s.regs[REG_PC] |= v << 8;
        self.cycle_no_access();
    }

    fn reti(&mut self) {
        self.ret();
        self.s.ime = true;
    }

    fn ret_cc(&mut self, opcode: u8) {
        if self.condition_code(opcode) {
            self.cycle_no_access();
            self.ret();
        } else {
            self.cycle_no_access();
        }
    }

    fn call_a16(&mut self) {
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        self.cycle_oam_bug(REG_SP);
        self.push_pc();
        self.s.regs[REG_PC] = addr;
    }

    fn ld_da8_a(&mut self) {
        let temp = self.read_pc();
        let a = self.a();
        self.cycle_write(0xFF00 + temp as u16, a);
    }

    fn ld_a_da8(&mut self) {
        self.s.regs[REG_AF] &= 0xFF;
        let temp = self.read_pc();
        let v = self.cycle_read(0xFF00 + temp as u16) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn ld_dc_a(&mut self) {
        let a = self.a();
        self.cycle_write(0xFF00 + (self.s.regs[REG_BC] & 0xFF), a);
    }

    fn ld_a_dc(&mut self) {
        self.s.regs[REG_AF] &= 0xFF;
        let v = self.cycle_read(0xFF00 + (self.s.regs[REG_BC] & 0xFF)) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn add_sp_r8(&mut self) {
        let sp = self.s.regs[REG_SP];
        let offset: i16 = self.read_pc() as i8 as i16;
        self.cycle_no_access();
        self.cycle_no_access();
        self.s.regs[REG_SP] = self.s.regs[REG_SP].wrapping_add(offset as u16);
        self.s.regs[REG_AF] &= 0xFF00;
        if (sp & 0xF) as i32 + (offset & 0xF) as i32 > 0xF {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (sp & 0xFF) as i32 + (offset & 0xFF) as i32 > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn jp_hl(&mut self) {
        self.s.regs[REG_PC] = self.s.regs[REG_HL];
    }

    fn ld_da16_a(&mut self) {
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        let a = self.a();
        self.cycle_write(addr, a);
    }

    fn ld_a_da16(&mut self) {
        self.s.regs[REG_AF] &= 0xFF;
        let mut addr = self.read_pc() as u16;
        addr |= (self.read_pc() as u16) << 8;
        let v = self.cycle_read(addr) as u16;
        self.s.regs[REG_AF] |= v << 8;
    }

    fn di(&mut self) {
        self.s.ime = false;
    }

    fn ei(&mut self) {
        if !self.s.ime && !self.s.ime_toggle {
            self.s.ime_toggle = true;
        }
    }

    fn ld_hl_sp_r8(&mut self) {
        self.s.regs[REG_AF] &= 0xFF00;
        let offset: i16 = self.read_pc() as i8 as i16;
        self.cycle_no_access();
        let sp = self.s.regs[REG_SP];
        self.s.regs[REG_HL] = sp.wrapping_add(offset as u16);
        if (sp & 0xF) as i32 + (offset & 0xF) as i32 > 0xF {
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
        }
        if (sp & 0xFF) as i32 + (offset & 0xFF) as i32 > 0xFF {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
    }

    fn ld_sp_hl(&mut self) {
        self.s.regs[REG_SP] = self.s.regs[REG_HL];
        self.cycle_oam_bug(REG_HL);
    }

    fn rlc_r(&mut self, opcode: u8) {
        let value = self.get_src_value(opcode);
        let carry = (value & 0x80) != 0;
        self.s.regs[REG_AF] &= 0xFF00;
        self.set_src_value(opcode, (value << 1) | carry as u8);
        if carry {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn rrc_r(&mut self, opcode: u8) {
        let mut value = self.get_src_value(opcode);
        let carry = (value & 0x01) != 0;
        self.s.regs[REG_AF] &= 0xFF00;
        value = (value >> 1) | ((carry as u8) << 7);
        self.set_src_value(opcode, value);
        if carry {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn rl_r(&mut self, opcode: u8) {
        let mut value = self.get_src_value(opcode);
        let carry = (self.s.regs[REG_AF] & CARRY_FLAG) != 0;
        let bit7 = (value & 0x80) != 0;
        self.s.regs[REG_AF] &= 0xFF00;
        value = (value << 1) | carry as u8;
        self.set_src_value(opcode, value);
        if bit7 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn rr_r(&mut self, opcode: u8) {
        let mut value = self.get_src_value(opcode);
        let carry = (self.s.regs[REG_AF] & CARRY_FLAG) != 0;
        let bit1 = (value & 0x1) != 0;
        self.s.regs[REG_AF] &= 0xFF00;
        value = (value >> 1) | ((carry as u8) << 7);
        self.set_src_value(opcode, value);
        if bit1 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn sla_r(&mut self, opcode: u8) {
        let value = self.get_src_value(opcode);
        let carry = (value & 0x80) != 0;
        self.s.regs[REG_AF] &= 0xFF00;
        self.set_src_value(opcode, value << 1);
        if carry {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if (value & 0x7F) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn sra_r(&mut self, opcode: u8) {
        let mut value = self.get_src_value(opcode);
        let bit7 = value & 0x80;
        self.s.regs[REG_AF] &= 0xFF00;
        if (value & 1) != 0 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        value = (value >> 1) | bit7;
        self.set_src_value(opcode, value);
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn srl_r(&mut self, opcode: u8) {
        let value = self.get_src_value(opcode);
        self.s.regs[REG_AF] &= 0xFF00;
        self.set_src_value(opcode, value >> 1);
        if (value & 1) != 0 {
            self.s.regs[REG_AF] |= CARRY_FLAG;
        }
        if (value >> 1) == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn swap_r(&mut self, opcode: u8) {
        let value = self.get_src_value(opcode);
        self.s.regs[REG_AF] &= 0xFF00;
        self.set_src_value(opcode, (value >> 4) | (value << 4));
        if value == 0 {
            self.s.regs[REG_AF] |= ZERO_FLAG;
        }
    }

    fn bit_r(&mut self, opcode: u8) {
        let value = self.get_src_value(opcode);
        let bit: u8 = 1 << ((opcode >> 3) & 7);
        if (opcode & 0xC0) == 0x40 {
            self.s.regs[REG_AF] &= 0xFF00 | CARRY_FLAG;
            self.s.regs[REG_AF] |= HALF_CARRY_FLAG;
            if (bit & value) == 0 {
                self.s.regs[REG_AF] |= ZERO_FLAG;
            }
        } else if (opcode & 0xC0) == 0x80 {
            self.set_src_value(opcode, value & !bit);
        } else if (opcode & 0xC0) == 0xC0 {
            self.set_src_value(opcode, value | bit);
        }
    }

    fn cb_prefix(&mut self) {
        let opcode = self.read_pc();
        match opcode >> 3 {
            0 => self.rlc_r(opcode),
            1 => self.rrc_r(opcode),
            2 => self.rl_r(opcode),
            3 => self.rr_r(opcode),
            4 => self.sla_r(opcode),
            5 => self.sra_r(opcode),
            6 => self.swap_r(opcode),
            7 => self.srl_r(opcode),
            _ => self.bit_r(opcode),
        }
    }

    /// The opcode table (`opcodes[256]` in sm83_cpu.c).
    #[inline]
    fn execute(&mut self, opcode: u8) {
        /* LD r,r helpers mirroring the LD_X_Y / LD_X_DHL / LD_DHL_Y macros */
        macro_rules! ld_x_y {
            (hi $x:expr, hi $y:expr) => {{ let v = hi!(self, $y); set_hi!(self, $x, v) }};
            (hi $x:expr, lo $y:expr) => {{ let v = lo!(self, $y); set_hi!(self, $x, v) }};
            (lo $x:expr, hi $y:expr) => {{ let v = hi!(self, $y); set_lo!(self, $x, v) }};
            (lo $x:expr, lo $y:expr) => {{ let v = lo!(self, $y); set_lo!(self, $x, v) }};
        }
        macro_rules! ld_x_dhl {
            (hi $x:expr) => {{ let v = self.cycle_read(self.hl()); set_hi!(self, $x, v) }};
            (lo $x:expr) => {{ let v = self.cycle_read(self.hl()); set_lo!(self, $x, v) }};
        }
        macro_rules! ld_dhl_y {
            (hi $y:expr) => {{ let v = hi!(self, $y); self.cycle_write(self.hl(), v) }};
            (lo $y:expr) => {{ let v = lo!(self, $y); self.cycle_write(self.hl(), v) }};
        }
        const BC: usize = REG_BC;
        const DE: usize = REG_DE;
        const HL: usize = REG_HL;
        const AF: usize = REG_AF;
        match opcode {
            0x00 => {}
            0x01 | 0x11 | 0x21 | 0x31 => self.ld_rr_d16(opcode),
            0x02 | 0x12 => self.ld_drr_a(opcode),
            0x03 | 0x13 | 0x23 | 0x33 => self.inc_rr(opcode),
            0x04 | 0x14 | 0x24 | 0x3C => self.inc_hr(opcode),
            0x05 | 0x15 | 0x25 | 0x3D => self.dec_hr(opcode),
            0x06 | 0x16 | 0x26 | 0x3E => self.ld_hr_d8(opcode),
            0x07 => self.rlca(),
            0x08 => self.ld_da16_sp(),
            0x09 | 0x19 | 0x29 | 0x39 => self.add_hl_rr(opcode),
            0x0A | 0x1A => self.ld_a_drr(opcode),
            0x0B | 0x1B | 0x2B | 0x3B => self.dec_rr(opcode),
            0x0C | 0x1C | 0x2C => self.inc_lr(opcode),
            0x0D | 0x1D | 0x2D => self.dec_lr(opcode),
            0x0E | 0x1E | 0x2E => self.ld_lr_d8(opcode),
            0x0F => self.rrca(),
            0x10 => self.stop(),
            0x17 => self.rla(),
            0x18 => self.jr_r8(),
            0x1F => self.rra(),
            0x20 | 0x28 | 0x30 | 0x38 => self.jr_cc_r8(opcode),
            0x22 => self.ld_dhli_a(),
            0x27 => self.daa(),
            0x2A => self.ld_a_dhli(),
            0x2F => self.cpl(),
            0x32 => self.ld_dhld_a(),
            0x34 => self.inc_dhl(),
            0x35 => self.dec_dhl(),
            0x36 => self.ld_dhl_d8(),
            0x37 => self.scf(),
            0x3A => self.ld_a_dhld(),
            0x3F => self.ccf(),

            /* 4X */
            0x40 => {} /* ld_b_b: debugger hook only */
            0x41 => ld_x_y!(hi BC, lo BC),
            0x42 => ld_x_y!(hi BC, hi DE),
            0x43 => ld_x_y!(hi BC, lo DE),
            0x44 => ld_x_y!(hi BC, hi HL),
            0x45 => ld_x_y!(hi BC, lo HL),
            0x46 => ld_x_dhl!(hi BC),
            0x47 => ld_x_y!(hi BC, hi AF),
            0x48 => ld_x_y!(lo BC, hi BC),
            0x49 => {}
            0x4A => ld_x_y!(lo BC, hi DE),
            0x4B => ld_x_y!(lo BC, lo DE),
            0x4C => ld_x_y!(lo BC, hi HL),
            0x4D => ld_x_y!(lo BC, lo HL),
            0x4E => ld_x_dhl!(lo BC),
            0x4F => ld_x_y!(lo BC, hi AF),
            /* 5X */
            0x50 => ld_x_y!(hi DE, hi BC),
            0x51 => ld_x_y!(hi DE, lo BC),
            0x52 => {}
            0x53 => ld_x_y!(hi DE, lo DE),
            0x54 => ld_x_y!(hi DE, hi HL),
            0x55 => ld_x_y!(hi DE, lo HL),
            0x56 => ld_x_dhl!(hi DE),
            0x57 => ld_x_y!(hi DE, hi AF),
            0x58 => ld_x_y!(lo DE, hi BC),
            0x59 => ld_x_y!(lo DE, lo BC),
            0x5A => ld_x_y!(lo DE, hi DE),
            0x5B => {}
            0x5C => ld_x_y!(lo DE, hi HL),
            0x5D => ld_x_y!(lo DE, lo HL),
            0x5E => ld_x_dhl!(lo DE),
            0x5F => ld_x_y!(lo DE, hi AF),
            /* 6X */
            0x60 => ld_x_y!(hi HL, hi BC),
            0x61 => ld_x_y!(hi HL, lo BC),
            0x62 => ld_x_y!(hi HL, hi DE),
            0x63 => ld_x_y!(hi HL, lo DE),
            0x64 => {}
            0x65 => ld_x_y!(hi HL, lo HL),
            0x66 => ld_x_dhl!(hi HL),
            0x67 => ld_x_y!(hi HL, hi AF),
            0x68 => ld_x_y!(lo HL, hi BC),
            0x69 => ld_x_y!(lo HL, lo BC),
            0x6A => ld_x_y!(lo HL, hi DE),
            0x6B => ld_x_y!(lo HL, lo DE),
            0x6C => ld_x_y!(lo HL, hi HL),
            0x6D => {}
            0x6E => ld_x_dhl!(lo HL),
            0x6F => ld_x_y!(lo HL, hi AF),
            /* 7X */
            0x70 => ld_dhl_y!(hi BC),
            0x71 => ld_dhl_y!(lo BC),
            0x72 => ld_dhl_y!(hi DE),
            0x73 => ld_dhl_y!(lo DE),
            0x74 => ld_dhl_y!(hi HL),
            0x75 => ld_dhl_y!(lo HL),
            0x76 => self.halt(),
            0x77 => ld_dhl_y!(hi AF),
            0x78 => ld_x_y!(hi AF, hi BC),
            0x79 => ld_x_y!(hi AF, lo BC),
            0x7A => ld_x_y!(hi AF, hi DE),
            0x7B => ld_x_y!(hi AF, lo DE),
            0x7C => ld_x_y!(hi AF, hi HL),
            0x7D => ld_x_y!(hi AF, lo HL),
            0x7E => ld_x_dhl!(hi AF),
            0x7F => {}

            0x80..=0x87 => {
                let v = self.get_src_value(opcode);
                self.alu_add(v)
            }
            0x88..=0x8F => {
                let v = self.get_src_value(opcode);
                self.adc_a_r(v)
            }
            0x90..=0x97 => {
                let v = self.get_src_value(opcode);
                self.alu_sub(v)
            }
            0x98..=0x9F => {
                let v = self.get_src_value(opcode);
                self.alu_sbc(v)
            }
            0xA0..=0xA7 => {
                let v = self.get_src_value(opcode);
                self.alu_and(v)
            }
            0xA8..=0xAF => {
                let v = self.get_src_value(opcode);
                self.alu_xor(v)
            }
            0xB0..=0xB7 => {
                let v = self.get_src_value(opcode);
                self.alu_or(v)
            }
            0xB8..=0xBF => {
                let v = self.get_src_value(opcode);
                self.alu_cp(v)
            }

            0xC0 | 0xC8 | 0xD0 | 0xD8 => self.ret_cc(opcode),
            0xC1 | 0xD1 | 0xE1 | 0xF1 => self.pop_rr(opcode),
            0xC2 | 0xCA | 0xD2 | 0xDA => self.jp_cc_a16(opcode),
            0xC3 => self.jp_a16(),
            0xC4 | 0xCC | 0xD4 | 0xDC => self.call_cc_a16(opcode),
            0xC5 | 0xD5 | 0xE5 | 0xF5 => self.push_rr(opcode),
            0xC6 => {
                let v = self.read_pc();
                self.alu_add(v)
            }
            0xC7 | 0xCF | 0xD7 | 0xDF | 0xE7 | 0xEF | 0xF7 | 0xFF => self.rst(opcode),
            0xC9 => self.ret(),
            0xCB => self.cb_prefix(),
            0xCD => self.call_a16(),
            0xCE => {
                let v = self.read_pc();
                self.adc_a_d8(v)
            }
            0xD6 => {
                let v = self.read_pc();
                self.alu_sub(v)
            }
            0xD9 => self.reti(),
            0xDE => {
                let v = self.read_pc();
                self.alu_sbc(v)
            }
            0xE0 => self.ld_da8_a(),
            0xE2 => self.ld_dc_a(),
            0xE6 => {
                let v = self.read_pc();
                self.alu_and(v)
            }
            0xE8 => self.add_sp_r8(),
            0xE9 => self.jp_hl(),
            0xEA => self.ld_da16_a(),
            0xEE => {
                let v = self.read_pc();
                self.alu_xor(v)
            }
            0xF0 => self.ld_a_da8(),
            0xF2 => self.ld_a_dc(),
            0xF3 => self.di(),
            0xF6 => {
                let v = self.read_pc();
                self.alu_or(v)
            }
            0xF8 => self.ld_hl_sp_r8(),
            0xF9 => self.ld_sp_hl(),
            0xFA => self.ld_a_da16(),
            0xFB => self.ei(),
            0xFE => {
                let v = self.read_pc();
                self.alu_cp(v)
            }
            /* 0xD3 0xDB 0xDD 0xE3 0xE4 0xEB 0xEC 0xED 0xF4 0xFC 0xFD */
            _ => self.ill(),
        }
    }

    /// GB_cpu_run
    pub fn cpu_run(&mut self) {
        if self.s.stopped {
            self.timing_sync();
            self.advance_cycles(4);
            if (self.s.io[IO_JOYP] & 0x30) != 0x30 {
                self.joyp_accessed = true;
            }
            if (self.s.io[IO_JOYP] & 0xF) != 0xF {
                self.leave_stop_mode();
                self.advance_cycles(8);
            }
            return;
        }

        if (self.s.interrupt_enable & 0x10) != 0 && (self.s.ime || self.s.halted) {
            self.timing_sync();
        }

        if self.s.halted && !self.is_cgb && !self.s.just_halted {
            self.advance_cycles(2);
        }

        let mut interrupt_queue = self.s.interrupt_enable & self.s.io[IO_IF] & 0x1F;

        if self.s.halted {
            self.advance_cycles(if self.is_cgb || self.s.just_halted { 4 } else { 2 });
        }
        self.s.just_halted = false;

        let effective_ime = self.s.ime;
        if self.s.ime_toggle {
            self.s.ime = !self.s.ime;
            self.s.ime_toggle = false;
        }

        if self.s.halted && !effective_ime && interrupt_queue != 0 {
            /* Wake up from HALT mode without calling interrupt code. */
            self.s.halted = false;
            if self.s.hdma_on_hblank && (self.s.io[IO_STAT] & 3) == 0 && self.s.allow_hdma_on_wake {
                self.s.hdma_on = true;
            }
            self.s.dma_cycles = 4;
            self.dma_run();
            self.s.speed_switch_halt_countdown = 0;
        } else if effective_ime && interrupt_queue != 0 {
            /* Call interrupt */
            self.s.halted = false;
            if self.s.hdma_on_hblank && (self.s.io[IO_STAT] & 3) == 0 && self.s.allow_hdma_on_wake {
                self.s.hdma_on = true;
            }
            self.s.dma_cycles = 4;
            self.dma_run();
            self.s.speed_switch_halt_countdown = 0;

            self.read_pc();
            self.cycle_oam_bug(REG_PC);
            self.s.regs[REG_PC] = self.s.regs[REG_PC].wrapping_sub(1);
            self.trigger_oam_bug(self.s.regs[REG_SP]);
            self.cycle_no_access();

            let pc = self.s.regs[REG_PC];
            let sp = self.sp_dec();
            self.cycle_write(sp, (pc >> 8) as u8);
            interrupt_queue = self.s.interrupt_enable;

            if self.s.regs[REG_SP] == IO_IF as u16 + 0xFF00 + 1 {
                self.s.regs[REG_SP] = self.s.regs[REG_SP].wrapping_sub(1);
                let pc = self.s.regs[REG_PC];
                interrupt_queue &= self.cycle_write_if(pc as u8);
            } else {
                let pc = self.s.regs[REG_PC];
                let sp = self.sp_dec();
                self.cycle_write(sp, pc as u8);
                interrupt_queue &= self.s.io[IO_IF] & 0x1F;
            }

            if interrupt_queue != 0 {
                let mut interrupt_bit: u8 = 0;
                while (interrupt_queue & 1) == 0 {
                    interrupt_queue >>= 1;
                    interrupt_bit += 1;
                }
                self.pending_cycles -= 2;
                self.flush_pending_cycles();
                self.pending_cycles = 2;
                self.s.io[IO_IF] &= !(1u8 << interrupt_bit);
                self.s.regs[REG_PC] = interrupt_bit as u16 * 8 + 0x40;
            } else {
                self.s.regs[REG_PC] = 0;
            }
            self.s.ime = false;
        } else if !self.s.halted {
            /* Run mode */
            let opcode = self.read_pc();
            if self.s.hdma_on {
                self.hdma_run();
            }
            if self.host.trace_enabled {
                let pc = self.s.regs[REG_PC].wrapping_sub(1);
                self.trace_instruction(pc, opcode);
            }
            if self.s.halt_bug {
                self.s.regs[REG_PC] = self.s.regs[REG_PC].wrapping_sub(1);
                self.s.halt_bug = false;
            }
            self.execute(opcode);
        }

        self.flush_pending_cycles();
    }
}
