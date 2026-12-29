//! Zig translation of SameBoy's emulation core (commit ea667ad) for the
//! DMG-B and CGB-E models, as used by gbbench. This file holds the emulator
//! state (GB_gameboy_t) and the parts of gb.c the benchmark needs: init,
//! reset, boot ROM and ROM loading, and GB_run.
const std = @import("std");
const apu = @import("apu.zig");
const cpu = @import("cpu.zig");
const mbc = @import("mbc.zig");
const display = @import("display.zig");
const timing = @import("timing.zig");

// Models (GB_model_t values).
pub const MODEL_DMG_B: u32 = 0x002;
pub const MODEL_SGB: u32 = 0x004;
pub const MODEL_MGB: u32 = 0x100;
pub const MODEL_CGB_0: u32 = 0x200;
pub const MODEL_CGB_A: u32 = 0x201;
pub const MODEL_CGB_B: u32 = 0x202;
pub const MODEL_CGB_C: u32 = 0x203;
pub const MODEL_CGB_D: u32 = 0x204;
pub const MODEL_CGB_E: u32 = 0x205;
pub const MODEL_FAMILY_MASK: u32 = 0xF00;
pub const MODEL_DMG_FAMILY: u32 = 0x000;
pub const MODEL_NO_SFC_BIT: u32 = 0x80;

// GB_vblank_type_t
pub const VBLANK_NORMAL: u8 = 0;
pub const VBLANK_LCD_OFF: u8 = 1;
pub const VBLANK_ARTIFICIAL: u8 = 2;
pub const VBLANK_REPEAT: u8 = 3;
pub const VBLANK_SKIPPED: u8 = 4;

pub const LCDC_PERIOD = 70224;
pub const CPU_FREQUENCY = 0x400000;

// Register indices
pub const AF = 0;
pub const BC = 1;
pub const DE = 2;
pub const HL = 3;
pub const SP = 4;
pub const PC = 5;

pub const CARRY_FLAG: u16 = 0x10;
pub const HALF_CARRY_FLAG: u16 = 0x20;
pub const SUBTRACT_FLAG: u16 = 0x40;
pub const ZERO_FLAG: u16 = 0x80;

pub const LCDC_BG_EN: u8 = 1;
pub const LCDC_OBJ_EN: u8 = 2;
pub const LCDC_OBJ_SIZE: u8 = 4;
pub const LCDC_BG_MAP: u8 = 8;
pub const LCDC_TILE_SEL: u8 = 0x10;
pub const LCDC_WIN_ENABLE: u8 = 0x20;
pub const LCDC_WIN_MAP: u8 = 0x40;
pub const LCDC_ENABLE: u8 = 0x80;

// IO registers
pub const IO_JOYP = 0x00;
pub const IO_SB = 0x01;
pub const IO_SC = 0x02;
pub const IO_DIV = 0x04;
pub const IO_TIMA = 0x05;
pub const IO_TMA = 0x06;
pub const IO_TAC = 0x07;
pub const IO_IF = 0x0F;
pub const IO_NR10 = 0x10;
pub const IO_NR11 = 0x11;
pub const IO_NR12 = 0x12;
pub const IO_NR13 = 0x13;
pub const IO_NR14 = 0x14;
pub const IO_NR21 = 0x16;
pub const IO_NR22 = 0x17;
pub const IO_NR23 = 0x18;
pub const IO_NR24 = 0x19;
pub const IO_NR30 = 0x1A;
pub const IO_NR31 = 0x1B;
pub const IO_NR32 = 0x1C;
pub const IO_NR33 = 0x1D;
pub const IO_NR34 = 0x1E;
pub const IO_NR41 = 0x20;
pub const IO_NR42 = 0x21;
pub const IO_NR43 = 0x22;
pub const IO_NR44 = 0x23;
pub const IO_NR50 = 0x24;
pub const IO_NR51 = 0x25;
pub const IO_NR52 = 0x26;
pub const IO_WAV_START = 0x30;
pub const IO_WAV_END = 0x3F;
pub const IO_LCDC = 0x40;
pub const IO_STAT = 0x41;
pub const IO_SCY = 0x42;
pub const IO_SCX = 0x43;
pub const IO_LY = 0x44;
pub const IO_LYC = 0x45;
pub const IO_DMA = 0x46;
pub const IO_BGP = 0x47;
pub const IO_OBP0 = 0x48;
pub const IO_OBP1 = 0x49;
pub const IO_WY = 0x4A;
pub const IO_WX = 0x4B;
pub const IO_KEY0 = 0x4C;
pub const IO_KEY1 = 0x4D;
pub const IO_VBK = 0x4F;
pub const IO_BANK = 0x50;
pub const IO_HDMA1 = 0x51;
pub const IO_HDMA2 = 0x52;
pub const IO_HDMA3 = 0x53;
pub const IO_HDMA4 = 0x54;
pub const IO_HDMA5 = 0x55;
pub const IO_RP = 0x56;
pub const IO_BGPI = 0x68;
pub const IO_BGPD = 0x69;
pub const IO_OBPI = 0x6A;
pub const IO_OBPD = 0x6B;
pub const IO_OPRI = 0x6C;
pub const IO_SVBK = 0x70;
pub const IO_PSM = 0x71;
pub const IO_PSWX = 0x72;
pub const IO_PSWY = 0x73;
pub const IO_PSW = 0x74;
pub const IO_PGB = 0x75;
pub const IO_PCM12 = 0x76;
pub const IO_PCM34 = 0x77;

pub const TIMA_RUNNING: u8 = 0;
pub const TIMA_RELOADING: u8 = 1;
pub const TIMA_RELOADED: u8 = 2;

pub const FRAMESKIP_LCD_TURNED_ON: u8 = 0;
pub const FRAMESKIP_FIRST_FRAME_RENDERED: u8 = 1;

pub const OBJECT_PRIORITY_X: u8 = 0;
pub const OBJECT_PRIORITY_INDEX: u8 = 1;

pub const KEY_MAX = 8;

pub const FifoItem = struct {
    pixel: u8 = 0,
    palette: u8 = 0,
    priority: u8 = 0,
    bg_priority: bool = false,
};

pub const FIFO_LENGTH = 8;

pub const Fifo = struct {
    fifo: [FIFO_LENGTH]FifoItem = @splat(.{}),
    read_end: u8 = 0,
    size: u8 = 0,
};

pub const MbcType = enum { no_mbc, mbc1, mbc2, mbc3, mbc5, mbc7, mmm01, huc1, huc3, tpp1, camera };

pub const Cartridge = struct {
    mbc_type: MbcType = .no_mbc,
    has_ram: bool = false,
    has_battery: bool = false,
    has_rtc: bool = false,
    has_rumble: bool = false,
};

pub const Mbc1Wiring = enum { standard, mbc1m };

/// The OAM and the two CGB palette data arrays are adjacent in SameBoy's
/// struct, and the OAM bug code can index past the end of the OAM into the
/// palettes. They are kept in one array so that this behaves as in C.
pub const OAM_SIZE = 0xA0;
pub const BG_PAL_OFFSET = 0xA0;
pub const OBJ_PAL_OFFSET = 0xE0;
pub const OAM_PAL_SIZE = 0x120;

pub const VblankCallback = *const fn (gb: *GB, vblank_type: u8) void;
pub const RgbEncodeCallback = *const fn (gb: *GB, r: u8, g: u8, b: u8) u32;
pub const ExecutionCallback = *const fn (gb: *GB, address: u16, opcode: u8) void;
pub const SampleCallback = *const fn (gb: *GB, sample: *const apu.Sample) void;

pub const GB = struct {
    // core_state
    registers: [6]u16 = @splat(0),
    ime: bool = false,
    interrupt_enable: u8 = 0,
    cgb_ram_bank: u8 = 0,
    model: u32 = 0,
    cgb_mode: bool = false,
    cgb_double_speed: bool = false,
    halted: bool = false,
    stopped: bool = false,
    boot_rom_finished: bool = false,
    ime_toggle: bool = false,
    halt_bug: bool = false,
    just_halted: bool = false,
    infrared_input: bool = false,
    extra_oam: [0xFF00 - 0xFEA0]u8 = @splat(0),
    ram_size: u32 = 0,
    ir_warmup: i32 = 0,
    effective_ir_input: bool = false,
    address_bus: u16 = 0,
    data_bus: u8 = 0,
    data_bus_decay_countdown: u32 = 0,
    ir_decay: i32 = 0,

    // dma
    hdma_on: bool = false,
    hdma_on_hblank: bool = false,
    hdma_steps_left: u8 = 0,
    hdma_current_src: u16 = 0,
    hdma_current_dest: u16 = 0,
    dma_current_dest: u8 = 0,
    last_dma_read: u8 = 0,
    dma_current_src: u16 = 0,
    dma_cycles: u16 = 0,
    dma_cycles_modulo: i8 = 0,
    dma_ppu_vram_conflict: bool = false,
    dma_ppu_vram_conflict_addr: u16 = 0,
    allow_hdma_on_wake: bool = false,
    dma_restarting: bool = false,

    // mbc (the C union's members, one set per supported mapper)
    mbc_rom_bank: u16 = 0,
    mbc_rom0_bank: u16 = 0,
    mbc_ram_bank: u8 = 0,
    mbc_ram_size: u32 = 0,
    mbc_ram_enable: bool = false,
    mbc1_bank_low: u5 = 0,
    mbc1_bank_high: u2 = 0,
    mbc1_mode: u1 = 0,
    mbc2_rom_bank: u4 = 0,
    mbc3_rom_bank: u8 = 0,
    mbc3_ram_bank: u3 = 0,
    mbc3_rtc_mapped: bool = false,
    mbc5_rom_bank_low: u8 = 0,
    mbc5_rom_bank_high: u1 = 0,
    mbc5_ram_bank: u4 = 0,
    rumble_strength: u8 = 0,
    cart_ir: bool = false,

    // hram
    hram: [0xFFFF - 0xFF80]u8 = @splat(0),
    io_registers: [0x80]u8 = @splat(0),

    // timing
    display_cycles: i32 = 0,
    display_state: i32 = 0,
    div_cycles: i32 = 0,
    div_state: i32 = 0,
    div_counter: u16 = 0,
    tima_reload_state: u8 = 0,
    serial_master_clock: bool = false,
    serial_mask: u8 = 0,
    double_speed_alignment: u8 = 0,
    serial_count: u8 = 0,
    speed_switch_halt_countdown: i32 = 0,
    speed_switch_countdown: u8 = 0,
    speed_switch_freeze: u8 = 0,
    cycles_since_vblank_callback: u32 = 0,
    lcd_disabled_outside_of_vblank: bool = false,
    allowed_pending_cycles: i32 = 0,
    mode3_batching_length: u16 = 0,
    joyp_switching_delay: u8 = 0,
    joyp_switch_value: u8 = 0,
    key_bounce_timing: [KEY_MAX]u16 = @splat(0),

    // apu
    apu: apu.Apu = .{},

    // video
    vram_size: u32 = 0,
    cgb_vram_bank: bool = false,
    /// oam[0xA0], background_palettes_data[0x40], object_palettes_data[0x40]
    oam: [OAM_PAL_SIZE]u8 = @splat(0),
    position_in_line: u8 = 0,
    stat_interrupt_line: bool = false,
    window_y: u8 = 0,
    frame_skip_state: u8 = 0,
    oam_read_blocked: bool = false,
    vram_read_blocked: bool = false,
    oam_write_blocked: bool = false,
    vram_write_blocked: bool = false,
    current_line: u8 = 0,
    ly_for_comparison: u16 = 0,
    bg_fifo: Fifo = .{},
    oam_fifo: Fifo = .{},
    fetcher_y: u8 = 0,
    cycles_for_line: u16 = 0,
    current_tile: u8 = 0,
    current_tile_attributes: u8 = 0,
    current_tile_data: [2]u8 = .{ 0, 0 },
    fetcher_state: u8 = 0,
    window_is_being_fetched: bool = false,
    wx_triggered: bool = false,
    visible_objs: [10]u8 = @splat(0),
    objects_x: [10]u8 = @splat(0),
    objects_y: [10]u8 = @splat(0),
    object_tile_data: [2]u8 = .{ 0, 0 },
    mode2_y_bus: u8 = 0,
    /// Union of mode2_x_bus and object_flags (the same bus).
    mode2_x_bus: u8 = 0,
    n_visible_objs: u8 = 0,
    orig_n_visible_objs: u8 = 0,
    oam_search_index: u8 = 0,
    accessed_oam_row: u8 = 0,
    mode_for_interrupt: u8 = 0,
    lyc_interrupt_line: bool = false,
    cgb_palettes_blocked: bool = false,
    current_lcd_line: u8 = 0,
    object_priority: u8 = 0,
    oam_ppu_blocked: bool = false,
    vram_ppu_blocked: bool = false,
    cgb_palettes_ppu_blocked: bool = false,
    object_fetch_aborted: bool = false,
    during_object_fetch: bool = false,
    object_low_line_address: u16 = 0,
    wy_triggered: bool = false,
    window_tile_x: u8 = 0,
    lcd_x: u8 = 0,
    is_odd_frame: bool = false,
    last_tile_data_address: u16 = 0,
    last_tile_index_address: u16 = 0,
    data_for_sel_glitch: u8 = 0,
    delayed_glitch_hblank_interrupt: bool = false,
    frame_repeat_countdown: u32 = 0,
    disable_window_pixel_insertion_glitch: bool = false,
    insert_bg_pixel: bool = false,
    cpu_vram_bus: u8 = 0,
    frame_parity_ticks: u32 = 0,
    last_tileset: bool = false,
    cgb_wx_glitch: bool = false,
    line_has_fractional_scrolling: bool = false,
    wy_check_modulo: u8 = 0,
    wy_check_scheduled: bool = false,
    wy_just_checked: bool = false,
    wx_166_interrupt_glitch: bool = false,

    // unsaved
    rom: []u8 = &.{},
    rom_size: u32 = 0,
    cartridge_type: usize = 0, // index into mbc.cart_defs
    mbc1_wiring: Mbc1Wiring = .standard,
    is_mbc30: bool = false,
    pending_cycles: u32 = 0,
    ram: [0x1000 * 8]u8 = @splat(0),
    vram: [0x2000 * 2]u8 = @splat(0),
    mbc_ram: []u8 = &.{},
    screen: ?[*]u32 = null,
    background_palettes_rgb: [0x20]u32 = @splat(0),
    object_palettes_rgb: [0x20]u32 = @splat(0),
    keys: [KEY_MAX]bool = @splat(false),
    objects_disabled: bool = false,
    background_disabled: bool = false,
    joyp_accessed: bool = false,
    illegal_inputs_allowed: bool = false,
    no_bouncing_emulation: bool = false,
    joypad_is_stable: bool = false,
    inputs_changed: bool = false,
    cycles_since_last_sync: u64 = 0,
    clock_rate: u32 = 0,
    unmultiplied_clock_rate: u32 = 0,
    data_bus_decay: u32 = 0,
    apu_output: apu.ApuOutput = .{},
    rgb_encode_callback: ?RgbEncodeCallback = null,
    vblank_callback: ?VblankCallback = null,
    execution_callback: ?ExecutionCallback = null,
    turbo: bool = false,
    turbo_dont_skip: bool = false,
    enable_skipped_frame_vblank_callbacks: bool = false,
    disable_rendering: bool = false,
    boot_rom: [0x900]u8 = @splat(0),
    vblank_just_occured: bool = false,
    cycles_since_run: u32 = 0,
    clock_multiplier: f64 = 0,
    battery_dirty: bool = false,
    wx_just_changed: bool = false,
    tile_sel_glitch: bool = false,
    disable_oam_corruption: bool = false,
    in_dma_read: bool = false,
    hdma_in_progress: bool = false,
    returned_open_bus: bool = false,
    addr_for_hdma_conflict: u16 = 0,
    during_div_write: bool = false,

    pub inline fn isCgb(gb: *const GB) bool {
        return gb.model >= MODEL_CGB_0;
    }

    pub inline fn cart(gb: *const GB) *const Cartridge {
        return &mbc.cart_defs[gb.cartridge_type];
    }

    pub inline fn a(gb: *const GB) u8 {
        return @truncate(gb.registers[AF] >> 8);
    }
};

/// GB_init. The caller provides a zero-initialised (default) GB.
pub fn init(gb: *GB, model: u32) void {
    gb.* = .{};
    gb.model = model;
    if (gb.isCgb()) {
        gb.ram_size = 0x1000 * 8;
        gb.vram_size = 0x2000 * 2;
    } else {
        gb.ram_size = 0x2000;
        gb.vram_size = 0x2000;
    }
    gb.cartridge_type = 0;
    gb.clock_multiplier = 1.0;
    gb.apu_output.max_cycles_per_sample = 0x400;
    gb.data_bus_decay = 12;
    reset(gb);
}

/// GB_reset (GB_reset_internal with quick = false), with GB_random()
/// returning 0 (GB_random_set_enabled(false)).
pub fn reset(gb: *GB) void {
    const mbc_ram_size = gb.mbc_ram_size;
    const model = gb.model;
    updateClockRate(gb);
    // memset(gb, 0, GB_SECTION_OFFSET(unsaved)): reset every saved field.
    const saved = gb.*;
    gb.* = .{};
    copyUnsaved(gb, &saved);
    gb.model = model;

    mbc.resetMbc(gb);

    gb.cgb_ram_bank = 1;
    gb.io_registers[IO_JOYP] = 0xCF;
    gb.mbc_ram_size = mbc_ram_size;
    if (gb.isCgb()) {
        gb.ram_size = 0x1000 * 8;
        gb.vram_size = 0x2000 * 2;
        @memset(gb.vram[0..gb.vram_size], 0);
        gb.cgb_mode = true;
        gb.object_priority = OBJECT_PRIORITY_INDEX;
    } else {
        gb.ram_size = 0x2000;
        gb.vram_size = 0x2000;
        @memset(gb.vram[0..gb.vram_size], 0);
        gb.object_priority = OBJECT_PRIORITY_X;
        display.updateDmgPalette(gb);
    }

    gb.serial_mask = 0x80;
    gb.io_registers[IO_SC] = 0x7E;
    gb.accessed_oam_row = 0xFF;
    gb.dma_current_dest = 0xA1;

    timing.setInternalDivCounter(gb, 8);
    gb.is_odd_frame = gb.model > MODEL_CGB_E;

    resetRam(gb);
    const v: u8 = if (gb.isCgb()) 0x00 else 0xFF;
    gb.io_registers[IO_DMA] = v;
    gb.io_registers[IO_OBP0] = v;
    gb.io_registers[IO_OBP1] = v;
    gb.apu.apu_cycles_in_2mhz = true;
}

/// Copies the fields of the "unsaved" section, which survive a reset.
fn copyUnsaved(gb: *GB, s: *const GB) void {
    gb.rom = s.rom;
    gb.rom_size = s.rom_size;
    gb.cartridge_type = s.cartridge_type;
    gb.mbc1_wiring = s.mbc1_wiring;
    gb.is_mbc30 = s.is_mbc30;
    gb.pending_cycles = s.pending_cycles;
    gb.ram = s.ram;
    gb.vram = s.vram;
    gb.mbc_ram = s.mbc_ram;
    gb.screen = s.screen;
    gb.background_palettes_rgb = s.background_palettes_rgb;
    gb.object_palettes_rgb = s.object_palettes_rgb;
    gb.keys = s.keys;
    gb.objects_disabled = s.objects_disabled;
    gb.background_disabled = s.background_disabled;
    gb.joyp_accessed = s.joyp_accessed;
    gb.illegal_inputs_allowed = s.illegal_inputs_allowed;
    gb.no_bouncing_emulation = s.no_bouncing_emulation;
    gb.joypad_is_stable = s.joypad_is_stable;
    gb.inputs_changed = s.inputs_changed;
    gb.cycles_since_last_sync = s.cycles_since_last_sync;
    gb.clock_rate = s.clock_rate;
    gb.unmultiplied_clock_rate = s.unmultiplied_clock_rate;
    gb.data_bus_decay = s.data_bus_decay;
    gb.apu_output = s.apu_output;
    gb.rgb_encode_callback = s.rgb_encode_callback;
    gb.vblank_callback = s.vblank_callback;
    gb.execution_callback = s.execution_callback;
    gb.turbo = s.turbo;
    gb.turbo_dont_skip = s.turbo_dont_skip;
    gb.enable_skipped_frame_vblank_callbacks = s.enable_skipped_frame_vblank_callbacks;
    gb.disable_rendering = s.disable_rendering;
    gb.boot_rom = s.boot_rom;
    gb.vblank_just_occured = s.vblank_just_occured;
    gb.cycles_since_run = s.cycles_since_run;
    gb.clock_multiplier = s.clock_multiplier;
    gb.battery_dirty = s.battery_dirty;
    gb.wx_just_changed = s.wx_just_changed;
    gb.tile_sel_glitch = s.tile_sel_glitch;
    gb.disable_oam_corruption = s.disable_oam_corruption;
    gb.in_dma_read = s.in_dma_read;
    gb.hdma_in_progress = s.hdma_in_progress;
    gb.returned_open_bus = s.returned_open_bus;
    gb.addr_for_hdma_conflict = s.addr_for_hdma_conflict;
    gb.during_div_write = s.during_div_write;
}

/// reset_ram with GB_random() == 0.
fn resetRam(gb: *GB) void {
    const r: u8 = 0; // GB_random()
    switch (gb.model) {
        MODEL_CGB_E => {
            var i: u32 = 0;
            while (i < gb.ram_size) : (i += 1) gb.ram[i] = r;
        },
        MODEL_DMG_B => {
            var i: u32 = 0;
            while (i < gb.ram_size) : (i += 1) {
                gb.ram[i] = r;
                if (i & 0x100 != 0) gb.ram[i] &= r else gb.ram[i] |= r;
            }
        },
        else => unreachable,
    }

    // HRAM
    if (gb.isCgb()) {
        for (&gb.hram) |*h| h.* = r;
    } else {
        for (&gb.hram, 0..) |*h, i| {
            if (i & 1 != 0) h.* = r | r | r else h.* = r & r & r;
        }
    }

    // OAM
    if (!gb.isCgb()) {
        for (gb.oam[0..OAM_SIZE], 0..) |*o, i| {
            if (i & 2 != 0) o.* = r & r & r else o.* = r | r | r;
        }
    }

    // Wave RAM
    if (!gb.isCgb()) {
        var i: usize = 0;
        while (i < IO_WAV_END - IO_WAV_START) : (i += 1) {
            if (i & 1 != 0) gb.io_registers[IO_WAV_START + i] = r & r & r else gb.io_registers[IO_WAV_START + i] = r | r | r;
        }
    }

    for (&gb.extra_oam) |*e| e.* = r;

    if (gb.isCgb()) {
        var i: usize = 0;
        while (i < 64) : (i += 1) {
            gb.oam[BG_PAL_OFFSET + i] = r;
            gb.oam[OBJ_PAL_OFFSET + i] = r;
        }
        var j: u8 = 0;
        while (j < 32) : (j += 1) {
            display.paletteChanged(gb, true, j * 2);
            display.paletteChanged(gb, false, j * 2);
        }
    }

    if (!gb.cart().has_battery) {
        @memset(gb.mbc_ram[0..gb.mbc_ram_size], 0xFF);
    }
}

pub fn updateClockRate(gb: *GB) void {
    gb.unmultiplied_clock_rate = CPU_FREQUENCY;
    gb.clock_rate = @intFromFloat(@as(f64, @floatFromInt(gb.unmultiplied_clock_rate)) * gb.clock_multiplier);
    apu.setSampleRate(gb, gb.apu_output.sample_rate);
}

pub fn loadBootRomFromBuffer(gb: *GB, buffer: []const u8) void {
    var size = buffer.len;
    if (size > gb.boot_rom.len) size = gb.boot_rom.len;
    @memset(&gb.boot_rom, 0xFF);
    @memcpy(gb.boot_rom[0..size], buffer[0..size]);
}

fn roundedRomSize(size_in: usize) usize {
    var size = (size_in + 0x3FFF) & ~@as(usize, 0x3FFF);
    while (size & (size - 1) != 0) {
        size |= size >> 1;
        size += 1;
    }
    if (size < 0x8000) size = 0x8000;
    return size;
}

pub fn loadRomFromBuffer(gb: *GB, allocator: std.mem.Allocator, buffer: []const u8) !void {
    const size = roundedRomSize(buffer.len);
    gb.rom_size = @intCast(size);
    const rom = try allocator.alloc(u8, size);
    @memset(rom, 0xFF);
    @memcpy(rom[0..buffer.len], buffer);
    gb.rom = rom;
    try mbc.configureCart(gb, allocator);
}

/// GB_run: one CPU step. Returns the time passed, in 8MHz ticks.
pub fn run(gb: *GB) u32 {
    gb.vblank_just_occured = false;
    gb.cycles_since_run = 0;
    cpu.cpuRun(gb);
    if (gb.io_registers[IO_IF] & 0x10 == 0 and (gb.io_registers[IO_JOYP] & 0x30) != 0x30) {
        gb.joyp_accessed = true;
    }
    return gb.cycles_since_run;
}
