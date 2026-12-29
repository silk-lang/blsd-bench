//! sm83_cpu.c: the SM83 CPU core, with SameBoy's memory access timing and
//! access-conflict model.
const gbm = @import("gb.zig");
const GB = gbm.GB;
const memory = @import("memory.zig");
const timing = @import("timing.zig");
const display = @import("display.zig");

const AF = gbm.AF;
const BC = gbm.BC;
const DE = gbm.DE;
const HL = gbm.HL;
const SP = gbm.SP;
const PC = gbm.PC;
const CARRY_FLAG = gbm.CARRY_FLAG;
const HALF_CARRY_FLAG = gbm.HALF_CARRY_FLAG;
const SUBTRACT_FLAG = gbm.SUBTRACT_FLAG;
const ZERO_FLAG = gbm.ZERO_FLAG;

const Conflict = enum(u8) {
    read_old = 0,
    read_new,
    write_cpu,
    stat_cgb,
    stat_dmg,
    palette_dmg,
    palette_cgb,
    dmg_lcdc,
    sgb_lcdc,
    wx_dmg,
    lcdc_cgb,
    lcdc_cgb_double,
    stat_cgb_double,
    nr10_cgb_double,
    scx_dmg_and_cgb_double,
};

const cgb_conflict_map: [0x80]Conflict = blk: {
    var m: [0x80]Conflict = @splat(.read_old);
    m[gbm.IO_LCDC] = .lcdc_cgb;
    m[gbm.IO_IF] = .write_cpu;
    m[gbm.IO_LYC] = .write_cpu;
    m[gbm.IO_WY] = .read_old;
    m[gbm.IO_STAT] = .stat_cgb;
    m[gbm.IO_BGP] = .palette_cgb;
    m[gbm.IO_OBP0] = .palette_cgb;
    m[gbm.IO_OBP1] = .palette_cgb;
    m[gbm.IO_SCX] = .read_old;
    m[gbm.IO_WX] = .write_cpu;
    break :blk m;
};

const cgb_double_conflict_map: [0x80]Conflict = blk: {
    var m: [0x80]Conflict = @splat(.read_old);
    m[gbm.IO_LCDC] = .lcdc_cgb_double;
    m[gbm.IO_IF] = .write_cpu;
    m[gbm.IO_LYC] = .read_old;
    m[gbm.IO_WY] = .read_old;
    m[gbm.IO_STAT] = .stat_cgb_double;
    m[gbm.IO_NR10] = .nr10_cgb_double;
    m[gbm.IO_SCX] = .scx_dmg_and_cgb_double;
    m[gbm.IO_WX] = .read_old;
    break :blk m;
};

const dmg_conflict_map: [0x80]Conflict = blk: {
    var m: [0x80]Conflict = @splat(.read_old);
    m[gbm.IO_IF] = .write_cpu;
    m[gbm.IO_LYC] = .read_old;
    m[gbm.IO_LCDC] = .dmg_lcdc;
    m[gbm.IO_SCY] = .read_new;
    m[gbm.IO_STAT] = .stat_dmg;
    m[gbm.IO_BGP] = .palette_dmg;
    m[gbm.IO_OBP0] = .palette_dmg;
    m[gbm.IO_OBP1] = .palette_dmg;
    m[gbm.IO_WY] = .read_old;
    m[gbm.IO_WX] = .wx_dmg;
    m[gbm.IO_SCX] = .scx_dmg_and_cgb_double;
    break :blk m;
};

inline fn adv(gb: *GB, cycles: u32) void {
    timing.advanceCycles(gb, @truncate(cycles));
}

fn cycleRead(gb: *GB, addr: u16) u8 {
    if (gb.pending_cycles != 0) {
        adv(gb, gb.pending_cycles);
    }
    gb.address_bus = addr;
    const ret = memory.readMemory(gb, addr);
    gb.pending_cycles = 4;
    return ret;
}

/// A special case for IF during ISR, returns the old value of IF.
fn cycleWriteIf(gb: *GB, value: u8) u8 {
    adv(gb, gb.pending_cycles);
    gb.address_bus = 0xFF00 + gbm.IO_IF;
    const old = gb.io_registers[gbm.IO_IF] & 0x1F;
    memory.writeMemory(gb, 0xFF00 + gbm.IO_IF, value);
    gb.pending_cycles = 4;
    return old;
}

fn cycleWrite(gb: *GB, addr: u16, value: u8) void {
    var conflict: Conflict = .read_old;
    if ((addr & 0xFF80) == 0xFF00) {
        const map: *const [0x80]Conflict = if (gb.isCgb())
            (if (gb.cgb_double_speed) &cgb_double_conflict_map else &cgb_conflict_map)
        else
            &dmg_conflict_map;
        conflict = map[addr & 0x7F];
    }
    switch (conflict) {
        .read_old => {
            adv(gb, gb.pending_cycles);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 4;
        },
        .read_new => {
            adv(gb, gb.pending_cycles -% 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 5;
        },
        .write_cpu => {
            adv(gb, gb.pending_cycles +% 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 3;
        },
        .stat_dmg => {
            adv(gb, gb.pending_cycles);
            display.displaySync(gb);
            if (gb.display_state == 7 and (gb.io_registers[gbm.IO_STAT] & 0x28) == 0x08) {
                memory.writeMemory(gb, addr, ~@as(u8, 0x20));
            } else {
                memory.writeMemory(gb, addr, 0xFF);
            }
            adv(gb, 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 3;
        },
        .stat_cgb => {
            const old_value = gb.io_registers[gbm.IO_STAT];
            adv(gb, gb.pending_cycles);
            memory.writeMemory(gb, addr, (old_value & 0x40) | (value & ~@as(u8, 0x40)));
            adv(gb, 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 3;
        },
        .stat_cgb_double => {
            const old_value = gb.io_registers[gbm.IO_STAT];
            adv(gb, gb.pending_cycles);
            memory.writeMemory(gb, addr, (value & ~@as(u8, 8)) | (old_value & 8));
            adv(gb, 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 3;
        },
        .palette_dmg => {
            adv(gb, gb.pending_cycles -% 2);
            const old_value = memory.readMemory(gb, addr);
            memory.writeMemory(gb, addr, value | old_value);
            adv(gb, 1);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 5;
        },
        .palette_cgb => {
            if (gb.model >= gbm.MODEL_CGB_D) {
                adv(gb, gb.pending_cycles -% 2);
                memory.writeMemory(gb, addr, value);
                gb.pending_cycles = 6;
            } else {
                adv(gb, gb.pending_cycles -% 1);
                memory.writeMemory(gb, addr, value);
                gb.pending_cycles = 5;
            }
        },
        .dmg_lcdc => {
            var old_value = memory.readMemory(gb, addr);
            adv(gb, gb.pending_cycles -% 2);
            display.displaySync(gb);
            if (gb.model != gbm.MODEL_MGB and gb.position_in_line == 0 and (value & gbm.LCDC_OBJ_EN) == 0) {
                old_value &= ~gbm.LCDC_OBJ_EN;
            } else if (gb.during_object_fetch and (value & gbm.LCDC_OBJ_EN) == 0) {
                old_value &= ~gbm.LCDC_OBJ_EN;
            }

            memory.writeMemory(gb, addr, old_value | (value & gbm.LCDC_BG_EN));
            adv(gb, 1);
            memory.writeMemory(gb, addr, value);

            if ((old_value & gbm.LCDC_WIN_ENABLE) != 0 and (value & gbm.LCDC_WIN_ENABLE) == 0 and gb.window_is_being_fetched) {
                gb.disable_window_pixel_insertion_glitch = true;
            }
            gb.pending_cycles = 5;
        },
        .sgb_lcdc => unreachable,
        .wx_dmg => {
            adv(gb, gb.pending_cycles);
            memory.writeMemory(gb, addr, value);
            gb.wx_just_changed = true;
            adv(gb, 1);
            gb.wx_just_changed = false;
            gb.pending_cycles = 3;
        },
        .lcdc_cgb => {
            const old = gb.io_registers[gbm.IO_LCDC];
            if (((~value & old) & gbm.LCDC_TILE_SEL) != 0) {
                adv(gb, gb.pending_cycles);
                memory.writeMemory(gb, addr, value);
                gb.tile_sel_glitch = true;
                adv(gb, 1);
                gb.tile_sel_glitch = false;
                gb.pending_cycles = 3;
            } else {
                adv(gb, gb.pending_cycles);
                memory.writeMemory(gb, addr, value);
                gb.pending_cycles = 4;
            }
        },
        .lcdc_cgb_double => {
            const old = gb.io_registers[gbm.IO_LCDC];
            adv(gb, gb.pending_cycles -% 2);
            const keep: u8 = gbm.LCDC_BG_EN | gbm.LCDC_ENABLE;
            memory.writeMemory(gb, addr, (value & ~keep) | (old & keep));
            gb.tile_sel_glitch = ((value ^ old) & gbm.LCDC_TILE_SEL) != 0;
            adv(gb, 2);
            gb.tile_sel_glitch = false;
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 4;
        },
        .scx_dmg_and_cgb_double => {
            adv(gb, gb.pending_cycles -% 2);
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 6;
        },
        .nr10_cgb_double => {
            adv(gb, gb.pending_cycles -% 1);
            gb.apu_output.square_sweep_disable_stepping = gb.model <= gbm.MODEL_CGB_C and (value & 7) == 0;
            adv(gb, 1);
            gb.apu_output.square_sweep_disable_stepping = false;
            memory.writeMemory(gb, addr, value);
            gb.pending_cycles = 4;
        },
    }
    gb.address_bus = addr;
}

inline fn cycleNoAccess(gb: *GB) void {
    gb.pending_cycles += 4;
}

fn cycleOamBug(gb: *GB, register_id: usize) void {
    if (gb.pending_cycles != 0) {
        adv(gb, gb.pending_cycles);
    }
    gb.address_bus = gb.registers[register_id];
    memory.triggerOamBug(gb, gb.registers[register_id]);
    gb.pending_cycles = 4;
}

fn flushPendingCycles(gb: *GB) void {
    if (gb.pending_cycles != 0) {
        adv(gb, gb.pending_cycles);
    }
    gb.pending_cycles = 0;
}

inline fn pcInc(gb: *GB) u16 {
    const pc = gb.registers[PC];
    gb.registers[PC] = pc +% 1;
    return pc;
}

inline fn readPc(gb: *GB) u8 {
    return cycleRead(gb, pcInc(gb));
}

const OpFn = *const fn (gb: *GB, opcode: u8) void;

fn ill(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.interrupt_enable = 0;
    gb.halted = true;
}

fn nop(gb: *GB, opcode: u8) void {
    _ = gb;
    _ = opcode;
}

fn enterStopMode(gb: *GB) void {
    memory.writeMemory(gb, 0xFF00 + gbm.IO_DIV, 0);
    if (!gb.ime) {
        gb.div_cycles = -4;
    }
    gb.stopped = true;
    gb.allow_hdma_on_wake = (gb.io_registers[gbm.IO_STAT] & 3) != 0;
    gb.oam_ppu_blocked = !gb.oam_read_blocked;
    gb.vram_ppu_blocked = !gb.vram_read_blocked;
    gb.cgb_palettes_ppu_blocked = !gb.cgb_palettes_blocked;
}

pub fn leaveStopMode(gb: *GB) void {
    gb.stopped = false;
    if (gb.hdma_on_hblank and (gb.io_registers[gbm.IO_STAT] & 3) == 0 and gb.allow_hdma_on_wake) {
        gb.hdma_on = true;
    }
    gb.dma_cycles = 4;
    memory.dmaRun(gb);
    gb.oam_ppu_blocked = false;
    gb.vram_ppu_blocked = false;
    gb.cgb_palettes_ppu_blocked = false;
}

fn stop(gb: *GB, opcode: u8) void {
    _ = opcode;
    flushPendingCycles(gb);
    _ = memory.readMemory(gb, gb.registers[PC]);
    if ((gb.io_registers[gbm.IO_JOYP] & 0x30) != 0x30) {
        gb.joyp_accessed = true;
    }
    const exit_by_joyp = (gb.io_registers[gbm.IO_JOYP] & 0xF) != 0xF;
    const speed_switch = (gb.io_registers[gbm.IO_KEY1] & 0x1) != 0 and !exit_by_joyp;
    const immediate_exit = speed_switch or exit_by_joyp;
    const interrupt_pending = (gb.interrupt_enable & gb.io_registers[gbm.IO_IF] & 0x1F) != 0;
    if (!exit_by_joyp) {
        if (!immediate_exit) {
            memory.dmaRun(gb);
        }
        enterStopMode(gb);
    }

    if (!interrupt_pending) {
        _ = readPc(gb);
    }

    if (speed_switch) {
        flushPendingCycles(gb);

        if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) != 0 and gb.cgb_double_speed) {
            if (gb.double_speed_alignment & 7 != 0) {
                gb.speed_switch_freeze = 2;
            }
        }

        if (gb.cgb_double_speed) {
            gb.cgb_double_speed = false;
        } else {
            gb.speed_switch_countdown = 6;
            gb.speed_switch_freeze = 1;
        }

        if (!interrupt_pending) {
            gb.speed_switch_halt_countdown = 0x20008;
            gb.speed_switch_freeze = 5;
        }

        gb.io_registers[gbm.IO_KEY1] = 0;
    }

    if (immediate_exit) {
        leaveStopMode(gb);
        if (!interrupt_pending) {
            memory.dmaRun(gb);
            gb.halted = true;
            gb.just_halted = true;
            gb.allow_hdma_on_wake = (gb.io_registers[gbm.IO_STAT] & 3) != 0;
        } else {
            gb.speed_switch_halt_countdown = 0;
        }
    }
}

fn ld_rr_d16(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    var value: u16 = readPc(gb);
    value |= @as(u16, readPc(gb)) << 8;
    gb.registers[register_id] = value;
}

fn ld_drr_a(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    cycleWrite(gb, gb.registers[register_id], gb.a());
}

fn inc_rr(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    cycleOamBug(gb, register_id);
    gb.registers[register_id] +%= 1;
}

fn inc_hr(gb: *GB, opcode: u8) void {
    const register_id = ((opcode >> 4) + 1) & 0x03;
    gb.registers[register_id] +%= 0x100;
    gb.registers[AF] &= ~(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
    if ((gb.registers[register_id] & 0x0F00) == 0) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((gb.registers[register_id] & 0xFF00) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn dec_hr(gb: *GB, opcode: u8) void {
    const register_id = ((opcode >> 4) + 1) & 0x03;
    gb.registers[register_id] -%= 0x100;
    gb.registers[AF] &= ~(ZERO_FLAG | HALF_CARRY_FLAG);
    gb.registers[AF] |= SUBTRACT_FLAG;
    if ((gb.registers[register_id] & 0x0F00) == 0xF00) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((gb.registers[register_id] & 0xFF00) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn ld_hr_d8(gb: *GB, opcode: u8) void {
    const register_id = ((opcode >> 4) + 1) & 0x03;
    gb.registers[register_id] &= 0xFF;
    gb.registers[register_id] |= @as(u16, readPc(gb)) << 8;
}

fn rlca(gb: *GB, opcode: u8) void {
    _ = opcode;
    const carry = (gb.registers[AF] & 0x8000) != 0;
    gb.registers[AF] = (gb.registers[AF] & 0xFF00) << 1;
    if (carry) gb.registers[AF] |= CARRY_FLAG | 0x0100;
}

fn rla(gb: *GB, opcode: u8) void {
    _ = opcode;
    const bit7 = (gb.registers[AF] & 0x8000) != 0;
    const carry = (gb.registers[AF] & CARRY_FLAG) != 0;
    gb.registers[AF] = (gb.registers[AF] & 0xFF00) << 1;
    if (carry) gb.registers[AF] |= 0x0100;
    if (bit7) gb.registers[AF] |= CARRY_FLAG;
}

fn ld_da16_sp(gb: *GB, opcode: u8) void {
    _ = opcode;
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    cycleWrite(gb, addr, @truncate(gb.registers[SP]));
    cycleWrite(gb, addr +% 1, @truncate(gb.registers[SP] >> 8));
}

fn add_hl_rr(gb: *GB, opcode: u8) void {
    const hl = gb.registers[HL];
    cycleNoAccess(gb);
    const register_id = (opcode >> 4) + 1;
    const rr = gb.registers[register_id];
    gb.registers[HL] = hl +% rr;
    gb.registers[AF] &= ~(SUBTRACT_FLAG | CARRY_FLAG | HALF_CARRY_FLAG);
    if ((((hl & 0xFFF) + (rr & 0xFFF)) & 0x1000) != 0) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (((@as(u32, hl) + @as(u32, rr)) & 0x10000) != 0) gb.registers[AF] |= CARRY_FLAG;
}

fn ld_a_drr(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    gb.registers[AF] &= 0xFF;
    gb.registers[AF] |= @as(u16, cycleRead(gb, gb.registers[register_id])) << 8;
}

fn dec_rr(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    cycleOamBug(gb, register_id);
    gb.registers[register_id] -%= 1;
}

fn inc_lr(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    const value: u8 = @as(u8, @truncate(gb.registers[register_id])) +% 1;
    gb.registers[register_id] = (gb.registers[register_id] & 0xFF00) | value;
    gb.registers[AF] &= ~(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
    if ((gb.registers[register_id] & 0x0F) == 0) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((gb.registers[register_id] & 0xFF) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn dec_lr(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    const value: u8 = @as(u8, @truncate(gb.registers[register_id])) -% 1;
    gb.registers[register_id] = (gb.registers[register_id] & 0xFF00) | value;
    gb.registers[AF] &= ~(ZERO_FLAG | HALF_CARRY_FLAG);
    gb.registers[AF] |= SUBTRACT_FLAG;
    if ((gb.registers[register_id] & 0x0F) == 0xF) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((gb.registers[register_id] & 0xFF) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn ld_lr_d8(gb: *GB, opcode: u8) void {
    const register_id = (opcode >> 4) + 1;
    gb.registers[register_id] &= 0xFF00;
    gb.registers[register_id] |= readPc(gb);
}

fn rrca(gb: *GB, opcode: u8) void {
    _ = opcode;
    const carry = (gb.registers[AF] & 0x100) != 0;
    gb.registers[AF] = (gb.registers[AF] >> 1) & 0xFF00;
    if (carry) gb.registers[AF] |= CARRY_FLAG | 0x8000;
}

fn rra(gb: *GB, opcode: u8) void {
    _ = opcode;
    const bit1 = (gb.registers[AF] & 0x0100) != 0;
    const carry = (gb.registers[AF] & CARRY_FLAG) != 0;
    gb.registers[AF] = (gb.registers[AF] >> 1) & 0xFF00;
    if (carry) gb.registers[AF] |= 0x8000;
    if (bit1) gb.registers[AF] |= CARRY_FLAG;
}

inline fn addSigned(x: u16, offset: i8) u16 {
    return x +% @as(u16, @bitCast(@as(i16, offset)));
}

fn jr_r8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const offset: i8 = @bitCast(readPc(gb));
    cycleOamBug(gb, PC);
    gb.registers[PC] = addSigned(gb.registers[PC], offset);
}

inline fn conditionCode(gb: *GB, opcode: u8) bool {
    return switch ((opcode >> 3) & 0x3) {
        0 => (gb.registers[AF] & ZERO_FLAG) == 0,
        1 => (gb.registers[AF] & ZERO_FLAG) != 0,
        2 => (gb.registers[AF] & CARRY_FLAG) == 0,
        3 => (gb.registers[AF] & CARRY_FLAG) != 0,
        else => unreachable,
    };
}

fn jr_cc_r8(gb: *GB, opcode: u8) void {
    const offset: i8 = @bitCast(readPc(gb));
    if (conditionCode(gb, opcode)) {
        gb.registers[PC] = addSigned(gb.registers[PC], offset);
        cycleOamBug(gb, PC);
    }
}

fn daa(gb: *GB, opcode: u8) void {
    _ = opcode;
    var result: i16 = @intCast(gb.registers[AF] >> 8);
    gb.registers[AF] &= ~(@as(u16, 0xFF00) | ZERO_FLAG);
    if ((gb.registers[AF] & SUBTRACT_FLAG) != 0) {
        if ((gb.registers[AF] & HALF_CARRY_FLAG) != 0) {
            result = (result - 0x06) & 0xFF;
        }
        if ((gb.registers[AF] & CARRY_FLAG) != 0) {
            result -= 0x60;
        }
    } else {
        if ((gb.registers[AF] & HALF_CARRY_FLAG) != 0 or (result & 0x0F) > 0x09) {
            result += 0x06;
        }
        if ((gb.registers[AF] & CARRY_FLAG) != 0 or result > 0x9F) {
            result += 0x60;
        }
    }
    if ((result & 0xFF) == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((result & 0x100) == 0x100) gb.registers[AF] |= CARRY_FLAG;
    gb.registers[AF] &= ~HALF_CARRY_FLAG;
    gb.registers[AF] |= @as(u16, @bitCast(result)) << 8;
}

fn cpl(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] ^= 0xFF00;
    gb.registers[AF] |= HALF_CARRY_FLAG | SUBTRACT_FLAG;
}

fn scf(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] |= CARRY_FLAG;
    gb.registers[AF] &= ~(HALF_CARRY_FLAG | SUBTRACT_FLAG);
}

fn ccf(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] ^= CARRY_FLAG;
    gb.registers[AF] &= ~(HALF_CARRY_FLAG | SUBTRACT_FLAG);
}

fn ld_dhli_a(gb: *GB, opcode: u8) void {
    _ = opcode;
    const hl = gb.registers[HL];
    gb.registers[HL] = hl +% 1;
    cycleWrite(gb, hl, gb.a());
}

fn ld_dhld_a(gb: *GB, opcode: u8) void {
    _ = opcode;
    const hl = gb.registers[HL];
    gb.registers[HL] = hl -% 1;
    cycleWrite(gb, hl, gb.a());
}

fn ld_a_dhli(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF;
    const hl = gb.registers[HL];
    gb.registers[HL] = hl +% 1;
    gb.registers[AF] |= @as(u16, cycleRead(gb, hl)) << 8;
}

fn ld_a_dhld(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF;
    const hl = gb.registers[HL];
    gb.registers[HL] = hl -% 1;
    gb.registers[AF] |= @as(u16, cycleRead(gb, hl)) << 8;
}

fn inc_dhl(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value: u8 = cycleRead(gb, gb.registers[HL]) +% 1;
    cycleWrite(gb, gb.registers[HL], value);
    gb.registers[AF] &= ~(SUBTRACT_FLAG | ZERO_FLAG | HALF_CARRY_FLAG);
    if ((value & 0x0F) == 0) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn dec_dhl(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value: u8 = cycleRead(gb, gb.registers[HL]) -% 1;
    cycleWrite(gb, gb.registers[HL], value);
    gb.registers[AF] &= ~(ZERO_FLAG | HALF_CARRY_FLAG);
    gb.registers[AF] |= SUBTRACT_FLAG;
    if ((value & 0x0F) == 0x0F) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn ld_dhl_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const data = readPc(gb);
    cycleWrite(gb, gb.registers[HL], data);
}

fn getSrcValue(gb: *GB, opcode: u8) u8 {
    const src_register_id = ((opcode >> 1) + 1) & 3;
    const src_low = (opcode & 1) != 0;
    if (src_register_id == AF) {
        if (src_low) return gb.a();
        return cycleRead(gb, gb.registers[HL]);
    }
    if (src_low) return @truncate(gb.registers[src_register_id]);
    return @truncate(gb.registers[src_register_id] >> 8);
}

fn setSrcValue(gb: *GB, opcode: u8, value: u8) void {
    const src_register_id = ((opcode >> 1) + 1) & 3;
    const src_low = (opcode & 1) != 0;
    if (src_register_id == AF) {
        if (src_low) {
            gb.registers[AF] &= 0xFF;
            gb.registers[AF] |= @as(u16, value) << 8;
        } else {
            cycleWrite(gb, gb.registers[HL], value);
        }
    } else {
        if (src_low) {
            gb.registers[src_register_id] &= 0xFF00;
            gb.registers[src_register_id] |= value;
        } else {
            gb.registers[src_register_id] &= 0xFF;
            gb.registers[src_register_id] |= @as(u16, value) << 8;
        }
    }
}

// 8-bit register codes as in the opcode encoding: b c d e h l (hl) a
const R8 = enum(u3) { b = 0, c = 1, d = 2, e = 3, h = 4, l = 5, dhl = 6, a = 7 };

inline fn r8Index(comptime r: R8) usize {
    return switch (r) {
        .b, .c => BC,
        .d, .e => DE,
        .h, .l => HL,
        .a => AF,
        .dhl => unreachable,
    };
}

inline fn r8High(comptime r: R8) bool {
    return switch (r) {
        .b, .d, .h, .a => true,
        else => false,
    };
}

inline fn getR8(gb: *GB, comptime r: R8) u8 {
    const v = gb.registers[r8Index(r)];
    return if (r8High(r)) @truncate(v >> 8) else @truncate(v);
}

inline fn setR8(gb: *GB, comptime r: R8, value: u8) void {
    const i = r8Index(r);
    if (r8High(r)) {
        gb.registers[i] = (gb.registers[i] & 0x00FF) | (@as(u16, value) << 8);
    } else {
        gb.registers[i] = (gb.registers[i] & 0xFF00) | value;
    }
}

/// LD x,y / LD x,(hl) / LD (hl),y, generated for every couple at compile
/// time like SameBoy's LD_X_Y macros.
fn ldXY(comptime x: R8, comptime y: R8) OpFn {
    return struct {
        fn f(gb: *GB, opcode: u8) void {
            _ = opcode;
            if (x == .dhl) {
                cycleWrite(gb, gb.registers[HL], getR8(gb, y));
            } else if (y == .dhl) {
                setR8(gb, x, cycleRead(gb, gb.registers[HL]));
            } else {
                setR8(gb, x, getR8(gb, y));
            }
        }
    }.f;
}

fn ld_b_b(gb: *GB, opcode: u8) void {
    _ = gb;
    _ = opcode;
}

fn add_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a +% value) << 8;
    if (a +% value == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) + (value & 0xF) > 0x0F) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) + @as(u32, value) > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn adc_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    const carry: u8 = @intFromBool((gb.registers[AF] & CARRY_FLAG) != 0);
    gb.registers[AF] = @as(u16, a +% value +% carry) << 8;
    if (a +% value +% carry == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) + (value & 0xF) + carry > 0x0F) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) + @as(u32, value) + carry > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn sub_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] = (@as(u16, a -% value) << 8) | SUBTRACT_FLAG;
    if (a == value) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF)) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (a < value) gb.registers[AF] |= CARRY_FLAG;
}

fn sbc_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    const carry: u8 = @intFromBool((gb.registers[AF] & CARRY_FLAG) != 0);
    gb.registers[AF] = (@as(u16, a -% value -% carry) << 8) | SUBTRACT_FLAG;
    if (a -% value -% carry == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF) + carry) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) -% @as(u32, value) -% carry > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn and_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] = (@as(u16, a & value) << 8) | HALF_CARRY_FLAG;
    if ((a & value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn xor_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a ^ value) << 8;
    if ((a ^ value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn or_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a | value) << 8;
    if ((a | value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn cp_a_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const a = gb.a();
    gb.registers[AF] &= 0xFF00;
    gb.registers[AF] |= SUBTRACT_FLAG;
    if (a == value) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF)) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (a < value) gb.registers[AF] |= CARRY_FLAG;
}

fn halt(gb: *GB, opcode: u8) void {
    _ = opcode;
    _ = cycleRead(gb, gb.registers[PC]);
    gb.pending_cycles = 0;

    if ((gb.interrupt_enable & gb.io_registers[gbm.IO_IF] & 0x1F) != 0) {
        if (gb.ime) {
            gb.halted = false;
            gb.registers[PC] -%= 1;
        } else {
            gb.halted = false;
            gb.halt_bug = true;
        }
    } else {
        gb.halted = true;
        gb.allow_hdma_on_wake = (gb.io_registers[gbm.IO_STAT] & 3) != 0;
    }
    gb.just_halted = true;
}

fn pop_rr(gb: *GB, opcode: u8) void {
    const register_id = ((opcode >> 4) + 1) & 3;
    var sp = gb.registers[SP];
    gb.registers[SP] = sp +% 1;
    gb.registers[register_id] = cycleRead(gb, sp);
    sp = gb.registers[SP];
    gb.registers[SP] = sp +% 1;
    gb.registers[register_id] |= @as(u16, cycleRead(gb, sp)) << 8;
    gb.registers[AF] &= 0xFFF0;
}

fn jp_cc_a16(gb: *GB, opcode: u8) void {
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    if (conditionCode(gb, opcode)) {
        cycleNoAccess(gb);
        gb.registers[PC] = addr;
    }
}

fn jp_a16(gb: *GB, opcode: u8) void {
    _ = opcode;
    var addr: u16 = cycleRead(gb, gb.registers[PC]);
    addr |= @as(u16, cycleRead(gb, gb.registers[PC] +% 1)) << 8;
    cycleNoAccess(gb);
    gb.registers[PC] = addr;
}

inline fn pushPc(gb: *GB) void {
    gb.registers[SP] -%= 1;
    cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[PC] >> 8));
    gb.registers[SP] -%= 1;
    cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[PC]));
}

fn call_cc_a16(gb: *GB, opcode: u8) void {
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    if (conditionCode(gb, opcode)) {
        cycleOamBug(gb, SP);
        pushPc(gb);
        gb.registers[PC] = addr;
    }
}

fn push_rr(gb: *GB, opcode: u8) void {
    cycleOamBug(gb, SP);
    const register_id = ((opcode >> 4) + 1) & 3;
    gb.registers[SP] -%= 1;
    cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[register_id] >> 8));
    gb.registers[SP] -%= 1;
    cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[register_id]));
}

fn add_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a +% value) << 8;
    if (a +% value == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) + (value & 0xF) > 0x0F) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) + @as(u32, value) > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn adc_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    const carry: u8 = @intFromBool((gb.registers[AF] & CARRY_FLAG) != 0);
    gb.registers[AF] = @as(u16, a +% value +% carry) << 8;
    if (gb.registers[AF] == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) + (value & 0xF) + carry > 0x0F) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) + @as(u32, value) + carry > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn sub_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] = (@as(u16, a -% value) << 8) | SUBTRACT_FLAG;
    if (a == value) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF)) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (a < value) gb.registers[AF] |= CARRY_FLAG;
}

fn sbc_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    const carry: u8 = @intFromBool((gb.registers[AF] & CARRY_FLAG) != 0);
    gb.registers[AF] = (@as(u16, a -% value -% carry) << 8) | SUBTRACT_FLAG;
    if (a -% value -% carry == 0) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF) + carry) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (@as(u32, a) -% @as(u32, value) -% carry > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn and_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] = (@as(u16, a & value) << 8) | HALF_CARRY_FLAG;
    if ((a & value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn xor_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a ^ value) << 8;
    if ((a ^ value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn or_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] = @as(u16, a | value) << 8;
    if ((a | value) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn cp_a_d8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const value = readPc(gb);
    const a = gb.a();
    gb.registers[AF] &= 0xFF00;
    gb.registers[AF] |= SUBTRACT_FLAG;
    if (a == value) gb.registers[AF] |= ZERO_FLAG;
    if ((a & 0xF) < (value & 0xF)) gb.registers[AF] |= HALF_CARRY_FLAG;
    if (a < value) gb.registers[AF] |= CARRY_FLAG;
}

fn rst(gb: *GB, opcode: u8) void {
    cycleOamBug(gb, SP);
    pushPc(gb);
    gb.registers[PC] = opcode ^ 0xC7;
}

fn ret_op(gb: *GB, opcode: u8) void {
    _ = opcode;
    var sp = gb.registers[SP];
    gb.registers[SP] = sp +% 1;
    gb.registers[PC] = cycleRead(gb, sp);
    sp = gb.registers[SP];
    gb.registers[SP] = sp +% 1;
    gb.registers[PC] |= @as(u16, cycleRead(gb, sp)) << 8;
    cycleNoAccess(gb);
}

fn reti(gb: *GB, opcode: u8) void {
    ret_op(gb, opcode);
    gb.ime = true;
}

fn ret_cc(gb: *GB, opcode: u8) void {
    if (conditionCode(gb, opcode)) {
        cycleNoAccess(gb);
        ret_op(gb, opcode);
    } else {
        cycleNoAccess(gb);
    }
}

fn call_a16(gb: *GB, opcode: u8) void {
    _ = opcode;
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    cycleOamBug(gb, SP);
    pushPc(gb);
    gb.registers[PC] = addr;
}

fn ld_da8_a(gb: *GB, opcode: u8) void {
    _ = opcode;
    const temp = readPc(gb);
    cycleWrite(gb, 0xFF00 + @as(u16, temp), gb.a());
}

fn ld_a_da8(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF;
    const temp = readPc(gb);
    gb.registers[AF] |= @as(u16, cycleRead(gb, 0xFF00 + @as(u16, temp))) << 8;
}

fn ld_dc_a(gb: *GB, opcode: u8) void {
    _ = opcode;
    cycleWrite(gb, 0xFF00 + (gb.registers[BC] & 0xFF), gb.a());
}

fn ld_a_dc(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF;
    gb.registers[AF] |= @as(u16, cycleRead(gb, 0xFF00 + (gb.registers[BC] & 0xFF))) << 8;
}

fn add_sp_r8(gb: *GB, opcode: u8) void {
    _ = opcode;
    const sp = gb.registers[SP];
    const offset: i16 = @as(i8, @bitCast(readPc(gb)));
    cycleNoAccess(gb);
    cycleNoAccess(gb);
    gb.registers[SP] +%= @bitCast(offset);
    gb.registers[AF] &= 0xFF00;
    const off: u16 = @bitCast(offset);
    if ((sp & 0xF) + (off & 0xF) > 0xF) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((sp & 0xFF) + (off & 0xFF) > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn jp_hl(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[PC] = gb.registers[HL];
}

fn ld_da16_a(gb: *GB, opcode: u8) void {
    _ = opcode;
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    cycleWrite(gb, addr, gb.a());
}

fn ld_a_da16(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF;
    var addr: u16 = readPc(gb);
    addr |= @as(u16, readPc(gb)) << 8;
    gb.registers[AF] |= @as(u16, cycleRead(gb, addr)) << 8;
}

fn di(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.ime = false;
}

fn ei(gb: *GB, opcode: u8) void {
    _ = opcode;
    if (!gb.ime and !gb.ime_toggle) {
        gb.ime_toggle = true;
    }
}

fn ld_hl_sp_r8(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[AF] &= 0xFF00;
    const offset: i16 = @as(i8, @bitCast(readPc(gb)));
    cycleNoAccess(gb);
    const off: u16 = @bitCast(offset);
    gb.registers[HL] = gb.registers[SP] +% off;
    if ((gb.registers[SP] & 0xF) + (off & 0xF) > 0xF) gb.registers[AF] |= HALF_CARRY_FLAG;
    if ((gb.registers[SP] & 0xFF) + (off & 0xFF) > 0xFF) gb.registers[AF] |= CARRY_FLAG;
}

fn ld_sp_hl(gb: *GB, opcode: u8) void {
    _ = opcode;
    gb.registers[SP] = gb.registers[HL];
    cycleOamBug(gb, HL);
}

fn rlc_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const carry = (value & 0x80) != 0;
    gb.registers[AF] &= 0xFF00;
    setSrcValue(gb, opcode, (value << 1) | @intFromBool(carry));
    if (carry) gb.registers[AF] |= CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn rrc_r(gb: *GB, opcode: u8) void {
    var value = getSrcValue(gb, opcode);
    const carry = (value & 0x01) != 0;
    gb.registers[AF] &= 0xFF00;
    value = (value >> 1) | (@as(u8, @intFromBool(carry)) << 7);
    setSrcValue(gb, opcode, value);
    if (carry) gb.registers[AF] |= CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn rl_r(gb: *GB, opcode: u8) void {
    var value = getSrcValue(gb, opcode);
    const carry = (gb.registers[AF] & CARRY_FLAG) != 0;
    const bit7 = (value & 0x80) != 0;
    gb.registers[AF] &= 0xFF00;
    value = (value << 1) | @intFromBool(carry);
    setSrcValue(gb, opcode, value);
    if (bit7) gb.registers[AF] |= CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn rr_r(gb: *GB, opcode: u8) void {
    var value = getSrcValue(gb, opcode);
    const carry = (gb.registers[AF] & CARRY_FLAG) != 0;
    const bit1 = (value & 0x1) != 0;
    gb.registers[AF] &= 0xFF00;
    value = (value >> 1) | (@as(u8, @intFromBool(carry)) << 7);
    setSrcValue(gb, opcode, value);
    if (bit1) gb.registers[AF] |= CARRY_FLAG;
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn sla_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const carry = (value & 0x80) != 0;
    gb.registers[AF] &= 0xFF00;
    setSrcValue(gb, opcode, value << 1);
    if (carry) gb.registers[AF] |= CARRY_FLAG;
    if ((value & 0x7F) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn sra_r(gb: *GB, opcode: u8) void {
    var value = getSrcValue(gb, opcode);
    const bit7 = value & 0x80;
    gb.registers[AF] &= 0xFF00;
    if ((value & 1) != 0) gb.registers[AF] |= CARRY_FLAG;
    value = (value >> 1) | bit7;
    setSrcValue(gb, opcode, value);
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn srl_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    gb.registers[AF] &= 0xFF00;
    setSrcValue(gb, opcode, value >> 1);
    if ((value & 1) != 0) gb.registers[AF] |= CARRY_FLAG;
    if ((value >> 1) == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn swap_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    gb.registers[AF] &= 0xFF00;
    setSrcValue(gb, opcode, (value >> 4) | (value << 4));
    if (value == 0) gb.registers[AF] |= ZERO_FLAG;
}

fn bit_r(gb: *GB, opcode: u8) void {
    const value = getSrcValue(gb, opcode);
    const bit: u8 = @as(u8, 1) << @as(u3, @truncate(opcode >> 3));
    if ((opcode & 0xC0) == 0x40) { // bit
        gb.registers[AF] &= 0xFF00 | CARRY_FLAG;
        gb.registers[AF] |= HALF_CARRY_FLAG;
        if ((bit & value) == 0) gb.registers[AF] |= ZERO_FLAG;
    } else if ((opcode & 0xC0) == 0x80) { // res
        setSrcValue(gb, opcode, value & ~bit);
    } else if ((opcode & 0xC0) == 0xC0) { // set
        setSrcValue(gb, opcode, value | bit);
    }
}

fn cb_prefix(gb: *GB, opcode_in: u8) void {
    _ = opcode_in;
    const opcode = readPc(gb);
    switch (opcode >> 3) {
        0 => rlc_r(gb, opcode),
        1 => rrc_r(gb, opcode),
        2 => rl_r(gb, opcode),
        3 => rr_r(gb, opcode),
        4 => sla_r(gb, opcode),
        5 => sra_r(gb, opcode),
        6 => swap_r(gb, opcode),
        7 => srl_r(gb, opcode),
        else => bit_r(gb, opcode),
    }
}

const opcodes: [256]OpFn = blk: {
    var t: [256]OpFn = undefined;
    const row0 = [16]OpFn{ nop, ld_rr_d16, ld_drr_a, inc_rr, inc_hr, dec_hr, ld_hr_d8, rlca, ld_da16_sp, add_hl_rr, ld_a_drr, dec_rr, inc_lr, dec_lr, ld_lr_d8, rrca };
    const row1 = [16]OpFn{ stop, ld_rr_d16, ld_drr_a, inc_rr, inc_hr, dec_hr, ld_hr_d8, rla, jr_r8, add_hl_rr, ld_a_drr, dec_rr, inc_lr, dec_lr, ld_lr_d8, rra };
    const row2 = [16]OpFn{ jr_cc_r8, ld_rr_d16, ld_dhli_a, inc_rr, inc_hr, dec_hr, ld_hr_d8, daa, jr_cc_r8, add_hl_rr, ld_a_dhli, dec_rr, inc_lr, dec_lr, ld_lr_d8, cpl };
    const row3 = [16]OpFn{ jr_cc_r8, ld_rr_d16, ld_dhld_a, inc_rr, inc_dhl, dec_dhl, ld_dhl_d8, scf, jr_cc_r8, add_hl_rr, ld_a_dhld, dec_rr, inc_hr, dec_hr, ld_hr_d8, ccf };
    for (0..16) |i| {
        t[0x00 + i] = row0[i];
        t[0x10 + i] = row1[i];
        t[0x20 + i] = row2[i];
        t[0x30 + i] = row3[i];
    }
    // 0x40-0x7F: LD x,y; x == y is nop (ld_b_b for 0x40), 0x76 is HALT
    for (0x40..0x80) |op| {
        const x: R8 = @enumFromInt((op >> 3) & 7);
        const y: R8 = @enumFromInt(op & 7);
        if (op == 0x76) {
            t[op] = halt;
        } else if (op == 0x40) {
            t[op] = ld_b_b;
        } else if (x == y) {
            t[op] = nop;
        } else {
            t[op] = ldXY(x, y);
        }
    }
    const alu = [8]OpFn{ add_a_r, adc_a_r, sub_a_r, sbc_a_r, and_a_r, xor_a_r, or_a_r, cp_a_r };
    for (0x80..0xC0) |op| {
        t[op] = alu[(op >> 3) & 7];
    }
    const rowC = [16]OpFn{ ret_cc, pop_rr, jp_cc_a16, jp_a16, call_cc_a16, push_rr, add_a_d8, rst, ret_cc, ret_op, jp_cc_a16, cb_prefix, call_cc_a16, call_a16, adc_a_d8, rst };
    const rowD = [16]OpFn{ ret_cc, pop_rr, jp_cc_a16, ill, call_cc_a16, push_rr, sub_a_d8, rst, ret_cc, reti, jp_cc_a16, ill, call_cc_a16, ill, sbc_a_d8, rst };
    const rowE = [16]OpFn{ ld_da8_a, pop_rr, ld_dc_a, ill, ill, push_rr, and_a_d8, rst, add_sp_r8, jp_hl, ld_da16_a, ill, ill, ill, xor_a_d8, rst };
    const rowF = [16]OpFn{ ld_a_da8, pop_rr, ld_a_dc, di, ill, push_rr, or_a_d8, rst, ld_hl_sp_r8, ld_sp_hl, ld_a_da16, ei, ill, ill, cp_a_d8, rst };
    for (0..16) |i| {
        t[0xC0 + i] = rowC[i];
        t[0xD0 + i] = rowD[i];
        t[0xE0 + i] = rowE[i];
        t[0xF0 + i] = rowF[i];
    }
    break :blk t;
};

pub fn cpuRun(gb: *GB) void {
    if (gb.stopped) {
        timing.timingSync(gb);
        timing.advanceCycles(gb, 4);
        if ((gb.io_registers[gbm.IO_JOYP] & 0x30) != 0x30) {
            gb.joyp_accessed = true;
        }
        if ((gb.io_registers[gbm.IO_JOYP] & 0xF) != 0xF) {
            leaveStopMode(gb);
            timing.advanceCycles(gb, 8);
        }
        return;
    }

    if ((gb.interrupt_enable & 0x10) != 0 and (gb.ime or gb.halted)) {
        timing.timingSync(gb);
    }

    if (gb.halted and !gb.isCgb() and !gb.just_halted) {
        timing.advanceCycles(gb, 2);
    }

    var interrupt_queue: u8 = gb.interrupt_enable & gb.io_registers[gbm.IO_IF] & 0x1F;

    if (gb.halted) {
        timing.advanceCycles(gb, if (gb.isCgb() or gb.just_halted) 4 else 2);
    }
    gb.just_halted = false;

    const effective_ime = gb.ime;
    if (gb.ime_toggle) {
        gb.ime = !gb.ime;
        gb.ime_toggle = false;
    }

    if (gb.halted and !effective_ime and interrupt_queue != 0) {
        // Wake up from HALT mode without calling interrupt code.
        gb.halted = false;
        if (gb.hdma_on_hblank and (gb.io_registers[gbm.IO_STAT] & 3) == 0 and gb.allow_hdma_on_wake) {
            gb.hdma_on = true;
        }
        gb.dma_cycles = 4;
        memory.dmaRun(gb);
        gb.speed_switch_halt_countdown = 0;
    } else if (effective_ime and interrupt_queue != 0) {
        // Call interrupt
        gb.halted = false;
        if (gb.hdma_on_hblank and (gb.io_registers[gbm.IO_STAT] & 3) == 0 and gb.allow_hdma_on_wake) {
            gb.hdma_on = true;
        }
        gb.dma_cycles = 4;
        memory.dmaRun(gb);
        gb.speed_switch_halt_countdown = 0;

        _ = readPc(gb);
        cycleOamBug(gb, PC);
        gb.registers[PC] -%= 1;
        memory.triggerOamBug(gb, gb.registers[SP]);
        cycleNoAccess(gb);

        gb.registers[SP] -%= 1;
        cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[PC] >> 8));
        interrupt_queue = gb.interrupt_enable;

        if (gb.registers[SP] == gbm.IO_IF + 0xFF00 + 1) {
            gb.registers[SP] -%= 1;
            interrupt_queue &= cycleWriteIf(gb, @truncate(gb.registers[PC]));
        } else {
            gb.registers[SP] -%= 1;
            cycleWrite(gb, gb.registers[SP], @truncate(gb.registers[PC]));
            interrupt_queue &= gb.io_registers[gbm.IO_IF] & 0x1F;
        }

        if (interrupt_queue != 0) {
            var interrupt_bit: u8 = 0;
            while (interrupt_queue & 1 == 0) {
                interrupt_queue >>= 1;
                interrupt_bit += 1;
            }
            gb.pending_cycles -= 2;
            flushPendingCycles(gb);
            gb.pending_cycles = 2;
            gb.io_registers[gbm.IO_IF] &= ~(@as(u8, 1) << @as(u3, @intCast(interrupt_bit)));
            gb.registers[PC] = @as(u16, interrupt_bit) * 8 + 0x40;
        } else {
            gb.registers[PC] = 0;
        }
        gb.ime = false;
    } else if (!gb.halted) {
        // Run mode
        const opcode = readPc(gb);
        if (gb.hdma_on) {
            memory.hdmaRun(gb);
        }
        if (gb.execution_callback) |cb| {
            cb(gb, gb.registers[PC] -% 1, opcode);
        }
        if (gb.halt_bug) {
            gb.registers[PC] -%= 1;
            gb.halt_bug = false;
        }
        opcodes[opcode](gb, opcode);
    }

    flushPendingCycles(gb);
}
