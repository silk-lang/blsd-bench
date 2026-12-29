//! memory.c: memory map reads and writes, OAM DMA, HDMA, OAM bug, open bus
//! and DMA bus conflicts.
const gbm = @import("gb.zig");
const GB = gbm.GB;
const apu = @import("apu.zig");
const display = @import("display.zig");
const timing = @import("timing.zig");
const joypad = @import("joypad.zig");
const mbc = @import("mbc.zig");

const Bus = enum { main, ram, vram };

inline fn busForAddr(gb: *GB, addr: u16) Bus {
    if (addr < 0x8000) return .main;
    if (addr < 0xA000) return .vram;
    if (addr < 0xC000) return .main;
    return if (gb.isCgb()) .ram else .main;
}

inline fn bitwiseGlitch(a: u16, b: u16, c: u16) u16 {
    return ((a ^ c) & (b ^ c)) ^ c;
}

inline fn bitwiseGlitchRead(a: u16, b: u16, c: u16) u16 {
    return b | (a & c);
}

inline fn bitwiseGlitchReadSecondary(a: u16, b: u16, c: u16, d: u16) u16 {
    return (b & (a | c | d)) | (a & c & d);
}

fn bitwiseGlitchTertiaryRead1(a: u16, b: u16, c: u16, d: u16, e: u16) u16 {
    return c | (a & b & d & e);
}

fn bitwiseGlitchTertiaryRead2(a: u16, b: u16, c: u16, d: u16, e: u16) u16 {
    return (c & (a | b | d | e)) | (a & b & d & e);
}

fn bitwiseGlitchTertiaryRead3(a: u16, b: u16, c: u16, d: u16, e: u16) u16 {
    return (c & (a | b | d | e)) | (b & d & e);
}

fn bitwiseGlitchQuaternaryReadDmg(a: u16, b: u16, c: u16, d: u16, e: u16, f: u16, g: u16, h: u16) u16 {
    _ = a;
    return (e & (h | g | (~d & f) | c | b)) | (c & g & h);
}

/// Reads the little-endian uint16_t at byte offset `off` of the OAM array
/// (which continues into the palette arrays, as in SameBoy's struct).
inline fn oam16(gb: *GB, off: usize) u16 {
    return @as(u16, gb.oam[off]) | (@as(u16, gb.oam[off + 1]) << 8);
}

inline fn setOam16(gb: *GB, off: usize, v: u16) void {
    gb.oam[off] = @truncate(v);
    gb.oam[off + 1] = @truncate(v >> 8);
}

pub fn triggerOamBug(gb: *GB, address: u16) void {
    if (gb.isCgb()) return;

    if (address >= 0xFE00 and address < 0xFF00) {
        display.displaySync(gb);
        if (gb.accessed_oam_row != 0xFF and gb.accessed_oam_row >= 8) {
            const row: usize = gb.accessed_oam_row;
            setOam16(gb, row, bitwiseGlitch(oam16(gb, row), oam16(gb, row - 8), oam16(gb, row - 4)));
            var i: usize = 2;
            while (i < 8) : (i += 1) {
                gb.oam[row + i] = gb.oam[row - 8 + i];
            }
        }
    }
}

fn oamBugSecondaryReadCorruption(gb: *GB) void {
    if (gb.accessed_oam_row < 0x98) {
        const row: usize = gb.accessed_oam_row;
        setOam16(gb, row - 8, bitwiseGlitchReadSecondary(oam16(gb, row - 16), oam16(gb, row - 8), oam16(gb, row), oam16(gb, row - 4)));
        var i: usize = 0;
        while (i < 8) : (i += 1) {
            gb.oam[row - 0x10 + i] = gb.oam[row - 0x08 + i];
        }
    }
}

fn oamBugQuaternaryReadCorruption(gb: *GB) void {
    if (gb.accessed_oam_row < 0x98) {
        const row: usize = gb.accessed_oam_row;
        setOam16(gb, row - 8, bitwiseGlitchQuaternaryReadDmg(oam16(gb, 0), oam16(gb, row), oam16(gb, row - 4), oam16(gb, row - 6), oam16(gb, row - 8), oam16(gb, row - 14), oam16(gb, row - 16), oam16(gb, row - 32)));
        var i: usize = 0;
        while (i < 8) : (i += 1) {
            const v = gb.oam[row - 0x08 + i];
            gb.oam[row - 0x20 + i] = v;
            gb.oam[row - 0x10 + i] = v;
        }
    }
}

const TertiaryOp = *const fn (a: u16, b: u16, c: u16, d: u16, e: u16) u16;

fn oamBugTertiaryReadCorruption(gb: *GB, bitwise_op: TertiaryOp) void {
    if (gb.accessed_oam_row < 0x98) {
        const row: usize = gb.accessed_oam_row;
        setOam16(gb, row - 8, bitwise_op(oam16(gb, row), oam16(gb, row - 4), oam16(gb, row - 8), oam16(gb, row - 16), oam16(gb, row - 32)));
        var i: usize = 0;
        while (i < 8) : (i += 1) {
            const v = gb.oam[row - 0x08 + i];
            gb.oam[row - 0x20 + i] = v;
            gb.oam[row - 0x10 + i] = v;
        }
    }
}

pub fn triggerOamBugRead(gb: *GB, address: u16) void {
    if (gb.isCgb()) return;

    if (address >= 0xFE00 and address < 0xFF00) {
        if (gb.accessed_oam_row != 0xFF and gb.accessed_oam_row >= 8) {
            const row: usize = gb.accessed_oam_row;
            if ((gb.accessed_oam_row & 0x18) == 0x10) {
                oamBugSecondaryReadCorruption(gb);
            } else if ((gb.accessed_oam_row & 0x18) == 0x00) {
                // DMG-B: not MGB, not SGB2
                if (gb.accessed_oam_row == 0x40) {
                    oamBugQuaternaryReadCorruption(gb);
                } else if (gb.accessed_oam_row == 0x20) {
                    oamBugTertiaryReadCorruption(gb, bitwiseGlitchTertiaryRead2);
                } else if (gb.accessed_oam_row == 0x60) {
                    oamBugTertiaryReadCorruption(gb, bitwiseGlitchTertiaryRead3);
                } else {
                    oamBugTertiaryReadCorruption(gb, bitwiseGlitchTertiaryRead1);
                }
            } else {
                const v = bitwiseGlitchRead(oam16(gb, row), oam16(gb, row - 8), oam16(gb, row - 4));
                setOam16(gb, row, v);
                setOam16(gb, row - 8, v);
            }
            var i: usize = 0;
            while (i < 8) : (i += 1) {
                gb.oam[row + i] = gb.oam[row - 8 + i];
            }
            if (gb.accessed_oam_row == 0x80) {
                var j: usize = 0;
                while (j < 8) : (j += 1) gb.oam[j] = gb.oam[row + j];
            }
        }
    }
}

fn isAddrInDmaUse(gb: *GB, addr: u16) bool {
    if (!isDmaActive(gb) or addr >= 0xFE00 or gb.hdma_in_progress) return false;
    if (gb.dma_current_dest == 0xFF or gb.dma_current_dest == 0x0) return false; // Warm up
    if (addr >= 0xFE00) return false;
    if (gb.dma_current_src == addr) return false; // Shortcut for DMA access flow
    if (gb.dma_current_src >= 0xE000 and (gb.dma_current_src & ~@as(u16, 0x2000)) == addr) return false;
    if (gb.isCgb()) {
        if (addr >= 0xC000) {
            return busForAddr(gb, gb.dma_current_src) != .vram;
        }
        if (gb.dma_current_src >= 0xE000) {
            return busForAddr(gb, addr) != .vram;
        }
    }
    return busForAddr(gb, addr) == busForAddr(gb, gb.dma_current_src);
}

fn readRom(gb: *GB, addr: u16) u8 {
    if (addr < 0x100 and !gb.boot_rom_finished) {
        return gb.boot_rom[addr];
    }
    if (addr >= 0x200 and addr < 0x900 and gb.isCgb() and !gb.boot_rom_finished) {
        return gb.boot_rom[addr];
    }
    if (gb.rom_size == 0) {
        return 0xFF;
    }
    const effective_address: u32 = @as(u32, addr & 0x3FFF) +% @as(u32, gb.mbc_rom0_bank) * 0x4000;
    return gb.rom[effective_address & (gb.rom_size - 1)];
}

fn readMbcRom(gb: *GB, addr: u16) u8 {
    const effective_address: u32 = @as(u32, addr & 0x3FFF) +% @as(u32, gb.mbc_rom_bank) * 0x4000;
    return gb.rom[effective_address & (gb.rom_size - 1)];
}

inline fn vramBank(gb: *GB) usize {
    return if (gb.cgb_vram_bank) 0x2000 else 0;
}

fn readVram(gb: *GB, addr_in: u16) u8 {
    var addr = addr_in;
    if (!isDmaActive(gb)) {
        // Prevent syncing from a DMA read. Batching doesn't happen during DMA anyway.
        display.displaySync(gb);
    } else {
        // (dma_current_dest & 0xE000) == 0x8000 is always false: dma_current_dest is a uint8_t.
    }

    if (gb.vram_read_blocked and !gb.in_dma_read) {
        return 0xFF;
    }
    if (gb.display_state == 22) {
        if (!gb.isCgb()) {
            if ((addr & 0x1000) != 0 and (gb.last_tile_data_address & 0x1000) == 0) {
                addr &= ~@as(u16, 0x1000);
            }
        } else if (!gb.cgb_double_speed) {
            if ((addr & 0x1000) != 0) {
                if (gb.model <= gbm.MODEL_CGB_C and (gb.last_tile_data_address & 0x1000) == 0) {
                    return 0;
                }
                addr = gb.last_tile_index_address;
            } else if ((gb.last_tile_data_address & 0x1000) != 0) {
                if (gb.model >= gbm.MODEL_CGB_E) {
                    const r = gb.cpu_vram_bus;
                    gb.cpu_vram_bus = gb.vram[(addr & 0x1FFF) + vramBank(gb)];
                    return r;
                }
                return gb.cpu_vram_bus;
            } else {
                addr = gb.last_tile_data_address;
            }
        }
    }
    gb.cpu_vram_bus = gb.vram[(addr & 0x1FFF) + vramBank(gb)];
    return gb.cpu_vram_bus;
}

fn readMbcRam(gb: *GB, addr: u16) u8 {
    if (!gb.mbc_ram_enable) {
        gb.returned_open_bus = true;
        return gb.data_bus;
    }

    if (gb.mbc_ram_size == 0) {
        gb.returned_open_bus = true;
        return gb.data_bus;
    }

    var effective_bank: u8 = gb.mbc_ram_bank;
    if (gb.cart().mbc_type == .mbc3 and !gb.is_mbc30) {
        effective_bank &= 0x3;
    }
    var ret = gb.mbc_ram[(@as(u32, addr & 0x1FFF) + @as(u32, effective_bank) * 0x2000) & (gb.mbc_ram_size - 1)];
    if (gb.cart().mbc_type == .mbc2) {
        ret |= 0xF0;
    }
    return ret;
}

inline fn readRam(gb: *GB, addr: u16) u8 {
    return gb.ram[addr & 0x0FFF];
}

inline fn readBankedRam(gb: *GB, addr: u16) u8 {
    return gb.ram[@as(usize, addr & 0x0FFF) + @as(usize, gb.cgb_ram_bank) * 0x1000];
}

inline fn syncPpuIfNeeded(gb: *GB, register_accessed: u8) void {
    switch (register_accessed) {
        gbm.IO_IF, gbm.IO_LCDC, gbm.IO_STAT, gbm.IO_SCY, gbm.IO_SCX, gbm.IO_LY, gbm.IO_LYC, gbm.IO_DMA, gbm.IO_BGP, gbm.IO_OBP0, gbm.IO_OBP1, gbm.IO_WY, gbm.IO_WX, gbm.IO_HDMA1, gbm.IO_HDMA2, gbm.IO_HDMA3, gbm.IO_HDMA4, gbm.IO_HDMA5, gbm.IO_BGPI, gbm.IO_BGPD, gbm.IO_OBPI, gbm.IO_OBPD, gbm.IO_OPRI => display.displaySync(gb),
        else => {},
    }
}

pub fn readOam(gb: *GB, addr: u8) u8 {
    if (addr < 0xA0) {
        return gb.oam[addr];
    }
    return switch (gb.model) {
        gbm.MODEL_CGB_E => (addr & 0xF0) | (addr >> 4),
        gbm.MODEL_DMG_B => 0,
        else => unreachable,
    };
}

fn readHighMemory(gb: *GB, addr: u16) u8 {
    if (addr < 0xFE00) {
        return readBankedRam(gb, addr);
    }

    if (addr < 0xFF00) {
        display.displaySync(gb);
        if (gb.oam_write_blocked and !gb.isCgb()) {
            if (!gb.disable_oam_corruption) {
                triggerOamBugRead(gb, addr);
            }
            return 0xFF;
        }

        if (isDmaActive(gb) and (gb.dma_current_dest != 0 or gb.dma_restarting)) {
            return 0xFF;
        }

        if (gb.oam_read_blocked) {
            if (!gb.isCgb() and !gb.disable_oam_corruption) {
                if (addr < 0xFEA0) {
                    const lo: usize = addr & 0xF8;
                    if (gb.accessed_oam_row == 0) {
                        const v = bitwiseGlitchRead(oam16(gb, 0), oam16(gb, lo), oam16(gb, addr & 0xFE));
                        setOam16(gb, lo, v);
                        setOam16(gb, 0, v);
                        var i: usize = 2;
                        while (i < 8) : (i += 1) {
                            gb.oam[i] = gb.oam[lo + i];
                        }
                    } else if (gb.accessed_oam_row == 0xA0) {
                        const target: usize = (addr & 7) | 0x98;
                        const a = oam16(gb, 0x9C);
                        const b = oam16(gb, target & ~@as(usize, 1));
                        var c = oam16(gb, lo);
                        switch (addr & 7) {
                            0, 1 => {
                                // DMG family
                                setOam16(gb, target & ~@as(usize, 1), (a & b) | (a & c) | (b & c));
                            },
                            2, 3 => {
                                c = oam16(gb, addr & 0xFE);
                                setOam16(gb, target & ~@as(usize, 1), (a & b) | (a & c) | (b & c));
                            },
                            4, 5 => {},
                            6, 7 => {
                                setOam16(gb, target & ~@as(usize, 1), bitwiseGlitchRead(a, b, c));
                            },
                            else => unreachable,
                        }
                        var i: usize = 0;
                        while (i < 8) : (i += 1) {
                            gb.oam[lo + i] = gb.oam[0x98 + i];
                        }
                    }
                }
            }
            return 0xFF;
        }

        return readOam(gb, @truncate(addr));
    }

    if (addr < 0xFF80) {
        const reg: u8 = @truncate(addr);
        syncPpuIfNeeded(gb, reg);
        switch (reg) {
            gbm.IO_IF => return gb.io_registers[gbm.IO_IF] | 0xE0,
            gbm.IO_TAC => return gb.io_registers[gbm.IO_TAC] | 0xF8,
            gbm.IO_STAT => return gb.io_registers[gbm.IO_STAT] | 0x80,
            gbm.IO_OPRI => {
                if (!gb.isCgb()) return 0xFF;
                return gb.io_registers[gbm.IO_OPRI] | 0xFE;
            },
            gbm.IO_PCM12 => {
                if (!gb.isCgb()) return 0xFF;
                apu.apuRun(gb, true);
                const hi: u8 = if (gb.apu.is_active[apu.SQUARE_2]) gb.apu.samples[apu.SQUARE_2] << 4 else 0;
                const lo: u8 = if (gb.apu.is_active[apu.SQUARE_1]) gb.apu.samples[apu.SQUARE_1] else 0;
                return (hi | lo) & (if (gb.model <= gbm.MODEL_CGB_C) gb.apu.pcm_mask[0] else 0xFF);
            },
            gbm.IO_PCM34 => {
                if (!gb.isCgb()) return 0xFF;
                apu.apuRun(gb, true);
                const hi: u8 = if (gb.apu.is_active[apu.NOISE]) gb.apu.samples[apu.NOISE] << 4 else 0;
                const lo: u8 = if (gb.apu.is_active[apu.WAVE]) gb.apu.samples[apu.WAVE] else 0;
                return (hi | lo) & (if (gb.model <= gbm.MODEL_CGB_C) gb.apu.pcm_mask[1] else 0xFF);
            },
            gbm.IO_JOYP => {
                gb.joyp_accessed = true;
                timing.timingSync(gb);
                if (gb.joyp_switching_delay != 0) {
                    return (gb.io_registers[reg] & ~@as(u8, 0x30)) | (gb.joyp_switch_value & 0x30);
                }
                return gb.io_registers[reg];
            },
            gbm.IO_TMA, gbm.IO_LCDC, gbm.IO_SCY, gbm.IO_SCX, gbm.IO_LY, gbm.IO_LYC, gbm.IO_BGP, gbm.IO_OBP0, gbm.IO_OBP1, gbm.IO_WY, gbm.IO_WX, gbm.IO_SC, gbm.IO_SB, gbm.IO_DMA => return gb.io_registers[reg],
            gbm.IO_TIMA => {
                if (gb.tima_reload_state == gbm.TIMA_RELOADING) return 0;
                return gb.io_registers[gbm.IO_TIMA];
            },
            gbm.IO_DIV => return @truncate(gb.div_counter >> 8),
            gbm.IO_HDMA5 => {
                if (!gb.cgb_mode) return 0xFF;
                return (if (gb.hdma_on or gb.hdma_on_hblank) @as(u8, 0) else 0x80) | ((gb.hdma_steps_left -% 1) & 0x7F);
            },
            gbm.IO_SVBK => {
                if (!gb.cgb_mode) return 0xFF;
                return gb.io_registers[gbm.IO_SVBK];
            },
            gbm.IO_VBK => {
                if (!gb.isCgb()) return 0xFF;
                return @as(u8, @intFromBool(gb.cgb_vram_bank)) | ~@as(u8, 0x1);
            },
            gbm.IO_BGPI, gbm.IO_OBPI => {
                if (!gb.isCgb()) return 0xFF;
                return gb.io_registers[reg] | 0x40;
            },
            gbm.IO_BGPD, gbm.IO_OBPD => {
                if (!gb.cgb_mode and gb.boot_rom_finished) return 0xFF;
                if (gb.cgb_palettes_blocked) return 0xFF;
                const index_reg = reg - 1;
                const base: usize = if (reg == gbm.IO_BGPD) gbm.BG_PAL_OFFSET else gbm.OBJ_PAL_OFFSET;
                return gb.oam[base + (gb.io_registers[index_reg] & 0x3F)];
            },
            gbm.IO_KEY1 => {
                if (!gb.cgb_mode) return 0xFF;
                return (gb.io_registers[gbm.IO_KEY1] & 0x7F) | (if (gb.cgb_double_speed) @as(u8, 0xFE) else 0x7E);
            },
            gbm.IO_BANK => return 0xFE | @as(u8, @intFromBool(gb.boot_rom_finished)),
            gbm.IO_RP => {
                if (!gb.cgb_mode) return 0xFF;
                var ret: u8 = (gb.io_registers[gbm.IO_RP] & 0xC1) | 0x2E;
                if (gb.model != gbm.MODEL_CGB_E) ret |= 0x10;
                if (((gb.io_registers[gbm.IO_RP] & 0xC0) == 0xC0 and gb.effective_ir_input) and gb.model <= gbm.MODEL_CGB_E) {
                    ret &= ~@as(u8, 2);
                }
                return ret;
            },
            gbm.IO_PSWX, gbm.IO_PSWY => return if (gb.isCgb()) gb.io_registers[reg] else 0xFF,
            gbm.IO_PSW => return if (gb.cgb_mode) gb.io_registers[reg] else 0xFF,
            gbm.IO_PGB => return if (gb.isCgb()) gb.io_registers[reg] | 0x8F else 0xFF,
            else => {
                if (reg >= gbm.IO_NR10 and reg <= gbm.IO_WAV_END) {
                    return apu.apuRead(gb, reg);
                }
                return 0xFF;
            },
        }
    }

    if (addr == 0xFFFF) {
        return gb.interrupt_enable;
    }

    return gb.hram[addr - 0xFF80];
}

inline fn readMap(gb: *GB, addr: u16) u8 {
    return switch (addr >> 12) {
        0, 1, 2, 3 => readRom(gb, addr),
        4, 5, 6, 7 => readMbcRom(gb, addr),
        8, 9 => readVram(gb, addr),
        0xA, 0xB => readMbcRam(gb, addr),
        0xC, 0xE => readRam(gb, addr),
        0xD => readBankedRam(gb, addr),
        0xF => readHighMemory(gb, addr),
        else => unreachable,
    };
}

pub fn readMemory(gb: *GB, addr_in: u16) u8 {
    var addr = addr_in;
    if (isAddrInDmaUse(gb, addr)) {
        if (gb.isCgb() and busForAddr(gb, addr) == .main and gb.dma_current_src >= 0xE000) {
            return 0xFF;
        }

        if (gb.isCgb() and busForAddr(gb, gb.dma_current_src) != .ram and addr >= 0xC000) {
            addr = ((gb.dma_current_src -% 1) & 0x1000) | (addr & 0xFFF) | 0xC000;
        } else if (gb.isCgb() and gb.dma_current_src >= 0xE000 and addr >= 0xC000) {
            addr = ((gb.dma_current_src -% 1) & 0x1000) | (addr & 0xFFF) | 0xC000;
        } else {
            addr = gb.dma_current_src -% 1;
        }
    }
    const data = readMap(gb, addr);

    if (busForAddr(gb, addr) == .main and addr < 0xFF00) {
        if (gb.returned_open_bus) {
            gb.returned_open_bus = false;
        } else {
            gb.data_bus = data;
            gb.data_bus_decay_countdown = gb.data_bus_decay;
        }
    }
    return data;
}

fn writeVram(gb: *GB, addr: u16, value: u8) void {
    display.displaySync(gb);
    if (gb.vram_write_blocked) {
        return;
    }
    gb.vram[(addr & 0x1FFF) + vramBank(gb)] = value;
}

fn writeMbcRam(gb: *GB, addr: u16, value: u8) void {
    if (!gb.mbc_ram_enable) return;

    if (gb.mbc_ram_size == 0) return;

    var effective_bank: u8 = gb.mbc_ram_bank;
    if (gb.cart().mbc_type == .mbc3 and !gb.is_mbc30) {
        effective_bank &= 0x3;
    }

    gb.mbc_ram[(@as(u32, addr & 0x1FFF) + @as(u32, effective_bank) * 0x2000) & (gb.mbc_ram_size - 1)] = value;
    gb.battery_dirty = true;
}

inline fn writeRam(gb: *GB, addr: u16, value: u8) void {
    gb.ram[addr & 0x0FFF] = value;
}

inline fn writeBankedRam(gb: *GB, addr: u16, value: u8) void {
    gb.ram[@as(usize, addr & 0x0FFF) + @as(usize, gb.cgb_ram_bank) * 0x1000] = value;
}

fn writeOam(gb: *GB, addr: u8, value: u8) void {
    if (addr < 0xA0) {
        gb.oam[addr] = value;
        return;
    }
    // CGB-E and DMG-B: writes to FEA0-FEFF are ignored
}

fn writeHighMemory(gb: *GB, addr: u16, value_in: u8) void {
    var value = value_in;
    if (addr < 0xFE00) {
        writeBankedRam(gb, addr, value);
        return;
    }

    if (addr < 0xFF00) {
        display.displaySync(gb);
        if (gb.oam_write_blocked) {
            triggerOamBug(gb, addr);
            return;
        }

        if (isDmaActive(gb)) {
            return;
        }

        if (gb.isCgb()) {
            writeOam(gb, @truncate(addr), value);
            return;
        }

        if (addr < 0xFEA0) {
            const lo: usize = addr & 0xF8;
            if (gb.accessed_oam_row == 0xA0) {
                var i: usize = 0;
                while (i < 8) : (i += 1) {
                    if ((i & 6) != (addr & 6)) {
                        gb.oam[lo + i] = gb.oam[0x98 + i];
                    } else {
                        gb.oam[lo + i] = @truncate(bitwiseGlitch(gb.oam[lo + i], gb.oam[0x9C], gb.oam[0x98 + i]));
                    }
                }
            }

            gb.oam[addr & 0xFF] = value;

            if (gb.accessed_oam_row == 0) {
                gb.oam[0] = @truncate(bitwiseGlitch(gb.oam[0], gb.oam[lo], gb.oam[addr & 0xFE]));
                gb.oam[1] = @truncate(bitwiseGlitch(gb.oam[1], gb.oam[lo + 1], gb.oam[(addr & 0xFE) | 1]));
                var i: usize = 2;
                while (i < 8) : (i += 1) {
                    gb.oam[i] = gb.oam[lo + i];
                }
            }
        } else if (gb.accessed_oam_row == 0) {
            gb.oam[addr & 0x7] = value;
        }
        return;
    }

    if (addr < 0xFF80) {
        const reg: u8 = @truncate(addr);
        syncPpuIfNeeded(gb, reg);

        switch (reg) {
            gbm.IO_WX => {
                gb.io_registers[reg] = value;
                display.updateWxGlitch(gb);
                return;
            },
            gbm.IO_IF, gbm.IO_SCX, gbm.IO_SCY, gbm.IO_BGP, gbm.IO_OBP0, gbm.IO_OBP1, gbm.IO_SB, gbm.IO_PSWX, gbm.IO_PSWY, gbm.IO_PSW, gbm.IO_PGB => {
                gb.io_registers[reg] = value;
                return;
            },
            gbm.IO_OPRI => {
                if ((!gb.boot_rom_finished or (gb.io_registers[gbm.IO_KEY0] & 8) != 0) and gb.isCgb()) {
                    gb.io_registers[reg] = value;
                    gb.object_priority = if (value & 1 != 0) gbm.OBJECT_PRIORITY_X else gbm.OBJECT_PRIORITY_INDEX;
                } else if (gb.cgb_mode) {
                    gb.io_registers[reg] = value;
                }
                return;
            },
            gbm.IO_WY => {
                gb.io_registers[reg] = value;
                gb.wy_check_scheduled = true;
                return;
            },
            gbm.IO_LYC => {
                if (gb.display_state == 29 and gb.isCgb()) {
                    gb.ly_for_comparison = 153;
                    display.statUpdate(gb);
                    gb.ly_for_comparison = 0;
                }

                gb.io_registers[reg] = value;

                if (!gb.isCgb() or (gb.display_state != 35 and
                    gb.display_state != 26 and
                    gb.display_state != 15 and
                    gb.display_state != 16))
                {
                    if (gb.display_state == 14 and gb.isCgb()) {
                        gb.ly_for_comparison = 153;
                        display.statUpdate(gb);
                        gb.ly_for_comparison = 0xFFFF;
                    } else {
                        display.statUpdate(gb);
                    }
                }
                return;
            },
            gbm.IO_TIMA => {
                if (gb.tima_reload_state != gbm.TIMA_RELOADED) {
                    gb.io_registers[gbm.IO_TIMA] = value;
                }
                return;
            },
            gbm.IO_TMA => {
                gb.io_registers[gbm.IO_TMA] = value;
                if (gb.tima_reload_state != gbm.TIMA_RUNNING) {
                    gb.io_registers[gbm.IO_TIMA] = value;
                }
                return;
            },
            gbm.IO_TAC => {
                timing.emulateTimerGlitch(gb, gb.io_registers[gbm.IO_TAC], value);
                gb.io_registers[gbm.IO_TAC] = value;
                return;
            },
            gbm.IO_LCDC => {
                if ((value & gbm.LCDC_ENABLE) != 0 and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) == 0) {
                    // LCD turned on
                    if (!gb.lcd_disabled_outside_of_vblank and
                        (gb.cycles_since_vblank_callback > 10 * 456))
                    {
                        display.displayVblank(gb, gbm.VBLANK_ARTIFICIAL);
                    }

                    gb.display_cycles = 0;
                    gb.display_state = 0;
                    gb.double_speed_alignment = 0;
                    gb.cycles_for_line = 0;
                    gb.frame_skip_state = gbm.FRAMESKIP_LCD_TURNED_ON;
                    timing.timingSync(gb);
                } else if ((value & gbm.LCDC_ENABLE) == 0 and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) != 0) {
                    // Sync after turning off LCD
                    gb.double_speed_alignment = 0;
                    if (gb.model <= gbm.MODEL_CGB_E) {
                        gb.is_odd_frame = !gb.is_odd_frame;
                    }
                    timing.timingSync(gb);
                    display.lcdOff(gb);
                }
                // Handle disabling objects while already fetching an object
                if (!gb.isCgb() and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_EN) != 0 and (value & gbm.LCDC_OBJ_EN) == 0) {
                    if (gb.during_object_fetch) {
                        gb.cycles_for_line +%= @truncate(@as(u32, @bitCast(@divTrunc(gb.display_cycles, 2))));
                        gb.display_cycles = 0;
                        gb.object_fetch_aborted = true;
                    }
                }
                gb.io_registers[gbm.IO_LCDC] = value;
                gb.wy_check_scheduled = true;
                return;
            },
            gbm.IO_STAT => {
                gb.io_registers[gbm.IO_STAT] &= 7;
                gb.io_registers[gbm.IO_STAT] |= value & ~@as(u8, 7);
                gb.io_registers[gbm.IO_STAT] |= 0x80;

                if (gb.cgb_double_speed and
                    gb.display_state == 8 and
                    gb.oam_search_index == 0 and
                    gb.display_cycles == 0 and
                    (value & 0x20) != 0)
                {
                    gb.mode_for_interrupt = 2;
                    display.statUpdate(gb);
                    gb.mode_for_interrupt = 0xFF;
                } else {
                    display.statUpdate(gb);
                }
                return;
            },
            gbm.IO_DIV => {
                gb.during_div_write = true;
                timing.setInternalDivCounter(gb, 0);
                gb.during_div_write = false;
                gb.div_state = 0;
                gb.div_cycles = 0;
                return;
            },
            gbm.IO_JOYP => {
                if ((gb.io_registers[gbm.IO_JOYP] & 0x30) != (value & 0x30)) {
                    if (!gb.isCgb()) {
                        if (gb.joyp_switching_delay != 0) {
                            gb.io_registers[gbm.IO_JOYP] = (gb.joyp_switch_value & 0xF0) | (gb.io_registers[gbm.IO_JOYP] & 0x0F);
                        }
                        gb.joyp_switch_value = value;
                        var delay: u8 = 0;
                        switch (((gb.io_registers[gbm.IO_JOYP] & 0x30) >> 4) | ((value & 0x30) >> 2)) {
                            0x4 => delay = 48,
                            0x6 => delay = 48, // not MGB
                            0x8 => delay = 24,
                            0x9 => delay = 24,
                            0xC => delay = 48,
                            0xD => delay = 24,
                            0xE => delay = 48,
                            else => {},
                        }
                        gb.joyp_switching_delay = @max(gb.joyp_switching_delay, delay);
                        if (gb.joyp_switching_delay != 0) {
                            value &= gb.io_registers[gbm.IO_JOYP];
                            gb.joypad_is_stable = false;
                        }
                    }
                    gb.io_registers[gbm.IO_JOYP] = (value & 0xF0) | (gb.io_registers[gbm.IO_JOYP] & 0x0F);
                    joypad.updateJoyp(gb);
                }
                return;
            },
            gbm.IO_BANK => {
                gb.boot_rom_finished = gb.boot_rom_finished or (value & 1) != 0;
                return;
            },
            gbm.IO_KEY0 => {
                if (gb.isCgb() and !gb.boot_rom_finished) {
                    gb.cgb_mode = (value & 0xC) == 0;
                    gb.io_registers[gbm.IO_KEY0] = value;
                }
                return;
            },
            gbm.IO_DMA => {
                gb.dma_restarting = (gb.dma_current_dest != 0xA1 and gb.dma_current_dest != 0xA0);
                gb.dma_cycles = 0;
                gb.dma_cycles_modulo = 2;
                gb.dma_current_dest = 0xFF;
                gb.dma_current_src = @as(u16, value) << 8;
                gb.io_registers[gbm.IO_DMA] = value;
                display.statUpdate(gb);
                return;
            },
            gbm.IO_SVBK => {
                if (gb.cgb_mode or (gb.isCgb() and !gb.boot_rom_finished)) {
                    gb.cgb_ram_bank = value & 0x7;
                    if (gb.cgb_ram_bank == 0) {
                        gb.cgb_ram_bank += 1;
                    }
                    gb.io_registers[gbm.IO_SVBK] = value | ~@as(u8, 0x7);
                }
                return;
            },
            gbm.IO_VBK => {
                if (!gb.cgb_mode) return;
                gb.cgb_vram_bank = (value & 0x1) != 0;
                return;
            },
            gbm.IO_BGPI, gbm.IO_OBPI => {
                if (!gb.isCgb()) return;
                gb.io_registers[reg] = value;
                return;
            },
            gbm.IO_BGPD, gbm.IO_OBPD => {
                if (!gb.cgb_mode and gb.boot_rom_finished) {
                    return;
                }

                const index_reg = reg - 1;
                if (gb.cgb_palettes_blocked) {
                    if ((gb.io_registers[index_reg] & 0x80) != 0) {
                        gb.io_registers[index_reg] +%= 1;
                        gb.io_registers[index_reg] |= 0x80;
                    }
                    return;
                }
                const base: usize = if (reg == gbm.IO_BGPD) gbm.BG_PAL_OFFSET else gbm.OBJ_PAL_OFFSET;
                gb.oam[base + (gb.io_registers[index_reg] & 0x3F)] = value;
                display.paletteChanged(gb, reg == gbm.IO_BGPD, gb.io_registers[index_reg] & 0x3F);
                if ((gb.io_registers[index_reg] & 0x80) != 0) {
                    gb.io_registers[index_reg] +%= 1;
                    gb.io_registers[index_reg] |= 0x80;
                }
                return;
            },
            gbm.IO_KEY1 => {
                if (!gb.cgb_mode) return;
                gb.io_registers[gbm.IO_KEY1] = value;
                return;
            },
            gbm.IO_HDMA1 => {
                if (gb.cgb_mode) {
                    gb.hdma_current_src &= 0xF0;
                    gb.hdma_current_src |= @as(u16, value) << 8;
                }
                if (gb.hdma_current_src >= 0xE000) {
                    gb.hdma_current_src |= 0xF000;
                }
                return;
            },
            gbm.IO_HDMA2 => {
                if (gb.cgb_mode) {
                    gb.hdma_current_src &= 0xFF00;
                    gb.hdma_current_src |= value & 0xF0;
                }
                return;
            },
            gbm.IO_HDMA3 => {
                if (gb.cgb_mode) {
                    gb.hdma_current_dest &= 0xF0;
                    gb.hdma_current_dest |= @as(u16, value) << 8;
                }
                return;
            },
            gbm.IO_HDMA4 => {
                if (gb.cgb_mode) {
                    gb.hdma_current_dest &= 0xFF00;
                    gb.hdma_current_dest |= value & 0xF0;
                }
                return;
            },
            gbm.IO_HDMA5 => {
                if (!gb.cgb_mode) return;
                gb.hdma_steps_left = (value & 0x7F) + 1;
                if ((value & 0x80) == 0 and gb.hdma_on_hblank) {
                    gb.hdma_on_hblank = false;
                    return;
                }
                gb.hdma_on = (value & 0x80) == 0;
                gb.hdma_on_hblank = (value & 0x80) != 0;
                if (gb.hdma_on_hblank and (gb.io_registers[gbm.IO_STAT] & 3) == 0 and gb.display_state != 7) {
                    gb.hdma_on = true;
                }
                return;
            },
            gbm.IO_SC => {
                gb.serial_count = 0;
                if (!gb.cgb_mode) {
                    value |= 2;
                }
                if (gb.serial_master_clock) {
                    timing.serialMasterEdge(gb);
                }
                gb.io_registers[gbm.IO_SC] = value | ~@as(u8, 0x83);
                gb.serial_mask = if (gb.cgb_mode and (value & 2) != 0) 4 else 0x80;
                return;
            },
            gbm.IO_RP => {
                if (!gb.isCgb()) return;
                gb.io_registers[gbm.IO_RP] = value;
                return;
            },
            else => {
                if (reg >= gbm.IO_NR10 and reg <= gbm.IO_WAV_END) {
                    apu.apuWrite(gb, reg, value);
                    return;
                }
                return;
            },
        }
    }

    if (addr == 0xFFFF) {
        display.displaySync(gb);
        gb.interrupt_enable = value;
        return;
    }

    gb.hram[addr - 0xFF80] = value;
}

inline fn writeMap(gb: *GB, addr: u16, value: u8) void {
    switch (addr >> 12) {
        0, 1, 2, 3, 4, 5, 6, 7 => mbc.writeMbc(gb, addr, value),
        8, 9 => writeVram(gb, addr, value),
        0xA, 0xB => writeMbcRam(gb, addr, value),
        0xC, 0xE => writeRam(gb, addr, value),
        0xD => writeBankedRam(gb, addr, value),
        0xF => writeHighMemory(gb, addr, value),
        else => unreachable,
    }
}

pub fn writeMemory(gb: *GB, addr_in: u16, value: u8) void {
    var addr = addr_in;
    if (busForAddr(gb, addr) == .main and addr < 0xFF00) {
        gb.data_bus = value;
        gb.data_bus_decay_countdown = gb.data_bus_decay;
    }

    write: {
        if (isAddrInDmaUse(gb, addr)) {
            const oam_write = addr >= 0xFE00;
            if (gb.isCgb() and busForAddr(gb, addr) == .main and gb.dma_current_src >= 0xE000) {
                return;
            }

            if (gb.isCgb() and (gb.dma_current_src < 0xC000 or gb.dma_current_src >= 0xE000) and addr >= 0xC000) {
                addr = ((gb.dma_current_src -% 1) & 0x1000) | (addr & 0xFFF) | 0xC000;
                break :write;
            } else if (gb.isCgb() and gb.dma_current_src >= 0xE000 and addr >= 0xC000) {
                addr = ((gb.dma_current_src -% 1) & 0x1000) | (addr & 0xFFF) | 0xC000;
            } else {
                addr = gb.dma_current_src -% 1;
            }
            if (gb.isCgb() or addr >= 0xA000) {
                const d: usize = @as(usize, gb.dma_current_dest) -% 1;
                if (addr < 0xA000) {
                    gb.oam[d] = 0;
                } else if (gb.model < gbm.MODEL_CGB_0 or gb.model == gbm.MODEL_CGB_B) {
                    gb.oam[d] &= value;
                } else if ((gb.model < gbm.MODEL_CGB_C or gb.model > gbm.MODEL_CGB_E) and !oam_write) {
                    gb.oam[d] = value;
                }
                if (gb.model < gbm.MODEL_CGB_E or addr >= 0xA000) return;
            }
        }
    }
    writeMap(gb, addr, value);
}

pub inline fn isDmaActive(gb: *GB) bool {
    return gb.dma_current_dest != 0xA1;
}

pub fn dmaRun(gb: *GB) void {
    if (gb.dma_current_dest == 0xA1) return;
    if (gb.halted or gb.stopped) return;
    var cycles: i32 = @as(i32, gb.dma_cycles) + gb.dma_cycles_modulo;
    gb.in_dma_read = true;
    while (cycles >= 4) {
        cycles -= 4;
        if (gb.dma_current_dest >= 0xA0) {
            gb.dma_current_dest +%= 1;
            if (gb.display_state == 8) {
                gb.io_registers[gbm.IO_STAT] |= 2;
                display.statUpdate(gb);
            }
            break;
        }
        if (gb.hdma_in_progress and (gb.hdma_steps_left > 1 or (gb.hdma_current_dest & 0xF) != 0xF)) {
            gb.dma_current_dest +%= 1;
        } else if (gb.dma_current_src < 0xE000) {
            const d = gb.dma_current_dest;
            gb.dma_current_dest +%= 1;
            gb.oam[d] = readMemory(gb, gb.dma_current_src);
        } else {
            const d = gb.dma_current_dest;
            gb.dma_current_dest +%= 1;
            if (gb.isCgb()) {
                gb.oam[d] = 0xFF;
            } else {
                gb.oam[d] = readMemory(gb, gb.dma_current_src & ~@as(u16, 0x2000));
            }
        }

        // dma_current_src must be the correct value during GB_read_memory
        gb.dma_current_src +%= 1;
        gb.dma_ppu_vram_conflict = false;
    }
    gb.in_dma_read = false;
    gb.dma_cycles_modulo = @intCast(cycles);
    gb.dma_cycles = 0;
}

pub fn hdmaRun(gb: *GB) void {
    const cycles: u8 = if (gb.cgb_double_speed) 4 else 2;
    gb.addr_for_hdma_conflict = 0xFFFF;
    const vram_base: u16 = if (gb.cgb_vram_bank) 0x2000 else 0;
    gb.hdma_in_progress = true;
    timing.advanceCycles(gb, cycles);
    while (gb.hdma_on) {
        var byte = gb.data_bus;
        gb.addr_for_hdma_conflict = 0xFFFF;

        if (gb.hdma_current_src < 0x8000 or
            (gb.hdma_current_src & 0xE000) == 0xC000 or
            (gb.hdma_current_src & 0xE000) == 0xA000)
        {
            byte = readMemory(gb, gb.hdma_current_src);
        }
        if (isDmaActive(gb) and (gb.dma_cycles_modulo == 2 or gb.cgb_double_speed)) {
            writeOam(gb, @truncate(gb.hdma_current_src), byte);
        }
        gb.hdma_current_src +%= 1;
        timing.advanceCycles(gb, cycles);
        if (gb.addr_for_hdma_conflict == 0xFFFF) {
            const addr: u16 = gb.hdma_current_dest & 0x1FFF;
            gb.hdma_current_dest +%= 1;
            gb.vram[vram_base + addr] = byte;
            if (gb.vram_write_blocked) {
                gb.vram[(vram_base ^ 0x2000) + addr] = byte;
            }
        } else {
            if (gb.model == gbm.MODEL_CGB_E or gb.cgb_double_speed) {
                gb.addr_for_hdma_conflict &= 0x1FFF;
                const addr: u16 = gb.hdma_current_dest & gb.addr_for_hdma_conflict & 0x1FFF;
                gb.vram[vram_base + addr] = byte;
                if (gb.vram_write_blocked) {
                    gb.vram[(vram_base ^ 0x2000) + addr] = byte;
                }
            }
            gb.hdma_current_dest +%= 1;
        }

        if ((gb.hdma_current_dest & 0xF) == 0) {
            gb.hdma_steps_left -%= 1;
            if (gb.hdma_steps_left == 0 or gb.hdma_current_dest == 0) {
                gb.hdma_on = false;
                gb.hdma_on_hblank = false;
            } else if (gb.hdma_on_hblank) {
                gb.hdma_on = false;
            }
        }
    }
    gb.hdma_in_progress = false;
    if (!gb.cgb_double_speed) {
        timing.advanceCycles(gb, 2);
    }
}
