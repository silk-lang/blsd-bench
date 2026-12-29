//! mbc.c: cartridge table and bank mapping (ROM only, MBC1 including
//! multicart wiring, MBC2, MBC3 without RTC, MBC5).
const std = @import("std");
const gbm = @import("gb.zig");
const GB = gbm.GB;
const Cartridge = gbm.Cartridge;

fn c(t: gbm.MbcType, ram: bool, bat: bool, rtc: bool, rumble: bool) Cartridge {
    return .{ .mbc_type = t, .has_ram = ram, .has_battery = bat, .has_rtc = rtc, .has_rumble = rumble };
}

/// GB_cart_defs
pub const cart_defs: [256]Cartridge = blk: {
    var t: [256]Cartridge = @splat(.{});
    t[0x00] = c(.no_mbc, false, false, false, false);
    t[0x01] = c(.mbc1, false, false, false, false);
    t[0x02] = c(.mbc1, true, false, false, false);
    t[0x03] = c(.mbc1, true, true, false, false);
    t[0x05] = c(.mbc2, true, false, false, false);
    t[0x06] = c(.mbc2, true, true, false, false);
    t[0x08] = c(.no_mbc, true, false, false, false);
    t[0x09] = c(.no_mbc, true, true, false, false);
    t[0x0B] = c(.mmm01, false, false, false, false);
    t[0x0C] = c(.mmm01, true, false, false, false);
    t[0x0D] = c(.mmm01, true, true, false, false);
    t[0x0F] = c(.mbc3, false, true, true, false);
    t[0x10] = c(.mbc3, true, true, true, false);
    t[0x11] = c(.mbc3, false, false, false, false);
    t[0x12] = c(.mbc3, true, false, false, false);
    t[0x13] = c(.mbc3, true, true, false, false);
    t[0x19] = c(.mbc5, false, false, false, false);
    t[0x1A] = c(.mbc5, true, false, false, false);
    t[0x1B] = c(.mbc5, true, true, false, false);
    t[0x1C] = c(.mbc5, false, false, false, true);
    t[0x1D] = c(.mbc5, true, false, false, true);
    t[0x1E] = c(.mbc5, true, true, false, true);
    t[0x22] = c(.mbc7, true, true, false, false);
    t[0xFC] = c(.camera, true, true, false, false);
    t[0xFD] = c(.no_mbc, false, false, false, false);
    t[0xFE] = c(.huc3, true, true, true, false);
    t[0xFF] = c(.huc1, true, true, false, false);
    break :blk t;
};

pub fn updateMbcMappings(gb: *GB) void {
    switch (gb.cart().mbc_type) {
        .no_mbc => return,
        .mbc1 => switch (gb.mbc1_wiring) {
            .standard => {
                gb.mbc_rom_bank = @as(u16, gb.mbc1_bank_low) | (@as(u16, gb.mbc1_bank_high) << 5);
                if (gb.mbc1_mode == 0) {
                    gb.mbc_ram_bank = 0;
                    gb.mbc_rom0_bank = 0;
                } else {
                    gb.mbc_ram_bank = gb.mbc1_bank_high;
                    gb.mbc_rom0_bank = @as(u16, gb.mbc1_bank_high) << 5;
                }
                if (gb.mbc_rom_bank & 0x1F == 0) {
                    gb.mbc_rom_bank +%= 1;
                }
            },
            .mbc1m => {
                gb.mbc_rom_bank = (@as(u16, gb.mbc1_bank_low) & 0xF) | (@as(u16, gb.mbc1_bank_high) << 4);
                if (gb.mbc1_mode == 0) {
                    gb.mbc_ram_bank = 0;
                    gb.mbc_rom0_bank = 0;
                } else {
                    gb.mbc_rom0_bank = @as(u16, gb.mbc1_bank_high) << 4;
                    gb.mbc_ram_bank = 0;
                }
                if (gb.mbc1_bank_low & 0x1F == 0) {
                    gb.mbc_rom_bank +%= 1;
                }
            },
        },
        .mbc2 => {
            gb.mbc_rom_bank = gb.mbc2_rom_bank;
            if (gb.mbc_rom_bank & 0xF == 0) {
                gb.mbc_rom_bank = 1;
            }
        },
        .mbc3 => {
            gb.mbc_rom_bank = gb.mbc3_rom_bank;
            gb.mbc_ram_bank = gb.mbc3_ram_bank;
            if (!gb.is_mbc30) {
                gb.mbc_rom_bank &= 0x7F;
            }
            if (gb.mbc_rom_bank == 0) {
                gb.mbc_rom_bank = 1;
            }
        },
        .mbc5 => {
            gb.mbc_rom_bank = @as(u16, gb.mbc5_rom_bank_low) | (@as(u16, gb.mbc5_rom_bank_high) << 8);
            gb.mbc_ram_bank = gb.mbc5_ram_bank;
        },
        else => unreachable,
    }
}

pub fn configureCart(gb: *GB, allocator: std.mem.Allocator) !void {
    // memset(GB_GET_SECTION(gb, mbc), 0, GB_SECTION_SIZE(mbc))
    gb.mbc_rom_bank = 0;
    gb.mbc_rom0_bank = 0;
    gb.mbc_ram_bank = 0;
    gb.mbc_ram_size = 0;
    gb.mbc_ram_enable = false;
    gb.mbc1_bank_low = 0;
    gb.mbc1_bank_high = 0;
    gb.mbc1_mode = 0;
    gb.mbc2_rom_bank = 0;
    gb.mbc3_rom_bank = 0;
    gb.mbc3_ram_bank = 0;
    gb.mbc3_rtc_mapped = false;
    gb.mbc5_rom_bank_low = 0;
    gb.mbc5_rom_bank_high = 0;
    gb.mbc5_ram_bank = 0;
    gb.rumble_strength = 0;
    gb.cart_ir = false;

    const rom = gb.rom;
    gb.cartridge_type = rom[0x147];
    if (gb.cart().mbc_type == .mmm01) {
        return error.UnsupportedCartridge;
    } else if (gb.rom_size > 0x8000) {
        const other = gb.rom_size - 0x8000;
        if (std.mem.eql(u8, rom[0x104..0x134], rom[other + 0x104 .. other + 0x134])) {
            if (cart_defs[rom[other + 0x147]].mbc_type == .mmm01) {
                return error.UnsupportedCartridge;
            } else if (rom[other + 0x147] == 0x11) {
                return error.UnsupportedCartridge; // treated as MMM01 by SameBoy
            }
        }
    }

    if (rom[0x147] == 0xBC and rom[0x149] == 0xC1 and rom[0x14A] == 0x65) {
        return error.UnsupportedCartridge; // TPP1
    }

    if (rom[0x147] == 0 and gb.rom_size > 0x8000) {
        gb.cartridge_type = 0x11;
    }

    if (!gb.cart().has_ram and gb.cart().mbc_type != .no_mbc and rom[0x149] != 0) {
        gb.cartridge_type += 1;
    }

    switch (gb.cart().mbc_type) {
        .no_mbc, .mbc1, .mbc2, .mbc3, .mbc5 => {},
        else => return error.UnsupportedCartridge,
    }
    if (gb.cart().has_rtc) return error.UnsupportedCartridge;

    gb.mbc_ram_size = 0;
    if (gb.cart().has_ram) {
        if (gb.cart().mbc_type == .mbc2) {
            gb.mbc_ram_size = 0x200;
        } else {
            const ram_sizes = [_]u32{ 0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000 };
            gb.mbc_ram_size = if (rom[0x149] < ram_sizes.len) ram_sizes[rom[0x149]] else 0;
        }
        if (gb.mbc_ram_size != 0) {
            const ram = try allocator.alloc(u8, gb.mbc_ram_size);
            @memset(ram, 0xFF);
            gb.mbc_ram = ram;
        }
    }

    if (gb.cart().mbc_type == .mbc1) {
        if (gb.rom_size >= 0x44000 and std.mem.eql(u8, rom[0x104..0x134], rom[0x40104..0x40134])) {
            gb.mbc1_wiring = .mbc1m;
        }
    }

    if (gb.cart().mbc_type == .mbc3) {
        if (gb.rom_size > 0x200000 or gb.mbc_ram_size > 0x8000) {
            gb.is_mbc30 = true;
        }
    }

    resetMbc(gb);
}

pub fn resetMbc(gb: *GB) void {
    gb.mbc_rom0_bank = 0;
    if (gb.cart().mbc_type == .mbc5) {
        gb.mbc5_rom_bank_low = 1;
        gb.mbc_rom_bank = 1;
    } else {
        gb.mbc_rom_bank = 1;
    }
}

/// write_mbc (memory.c)
pub fn writeMbc(gb: *GB, addr: u16, value_in: u8) void {
    var value = value_in;
    switch (gb.cart().mbc_type) {
        .no_mbc => return,
        .mbc1 => switch (addr & 0xF000) {
            0x0000, 0x1000 => gb.mbc_ram_enable = (value & 0xF) == 0xA,
            0x2000, 0x3000 => gb.mbc1_bank_low = @truncate(value),
            0x4000, 0x5000 => gb.mbc1_bank_high = @truncate(value),
            0x6000, 0x7000 => gb.mbc1_mode = @truncate(value),
            else => {},
        },
        .mbc2 => switch (addr & 0x4100) {
            0x0000 => gb.mbc_ram_enable = (value & 0xF) == 0xA,
            0x0100 => gb.mbc2_rom_bank = @truncate(value),
            else => {},
        },
        .mbc3 => switch (addr & 0xF000) {
            0x0000, 0x1000 => gb.mbc_ram_enable = (value & 0xF) == 0xA,
            0x2000, 0x3000 => gb.mbc3_rom_bank = value,
            0x4000, 0x5000 => {
                gb.mbc3_ram_bank = @truncate(value);
                gb.mbc3_rtc_mapped = value & 8 != 0;
            },
            0x6000, 0x7000 => {
                // RTC latch: no RTC carts are supported
                gb.battery_dirty = true;
            },
            else => {},
        },
        .mbc5 => switch (addr & 0xF000) {
            0x0000, 0x1000 => gb.mbc_ram_enable = value == 0x0A,
            0x2000 => gb.mbc5_rom_bank_low = value,
            0x3000 => gb.mbc5_rom_bank_high = @truncate(value),
            0x4000, 0x5000 => {
                if (gb.cart().has_rumble) {
                    if ((value & 8 != 0) != (gb.rumble_strength != 0)) {
                        gb.rumble_strength = if (gb.rumble_strength != 0) 0 else 3;
                    }
                    value &= 7;
                }
                gb.mbc5_ram_bank = @truncate(value);
            },
            else => {},
        },
        else => unreachable,
    }
    updateMbcMappings(gb);
}
