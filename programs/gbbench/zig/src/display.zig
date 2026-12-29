//! display.c: the PPU (modes, fetcher, FIFOs, objects, window, STAT/LY
//! timing, LCD on/off), DMG grey palette, CGB palettes with CORRECT_CURVES,
//! and the vblank callback types.
const gbm = @import("gb.zig");
const GB = gbm.GB;
const Fifo = gbm.Fifo;
const FifoItem = gbm.FifoItem;
const memory = @import("memory.zig");
const timing = @import("timing.zig");

const MODE2_LENGTH = 80;
const LINE_LENGTH = 456;
const LINES = 144;
const WIDTH = 160;
const VIRTUAL_LINES = gbm.LCDC_PERIOD / LINE_LENGTH; // = 154

const Color = struct { r: u8, g: u8, b: u8 };
const PALETTE_GREY = [5]Color{
    .{ .r = 0x00, .g = 0x00, .b = 0x00 },
    .{ .r = 0x55, .g = 0x55, .b = 0x55 },
    .{ .r = 0xAA, .g = 0xAA, .b = 0xAA },
    .{ .r = 0xFF, .g = 0xFF, .b = 0xFF },
    .{ .r = 0xFF, .g = 0xFF, .b = 0xFF },
};

inline fn encode(gb: *GB, r: u8, g: u8, b: u8) u32 {
    return gb.rgb_encode_callback.?(gb, r, g, b);
}

pub fn updateDmgPalette(gb: *GB) void {
    const palette = &PALETTE_GREY;
    if (gb.rgb_encode_callback != null and !gb.isCgb()) {
        var i: usize = 0;
        while (i < 4) : (i += 1) {
            const c = palette[3 - i];
            const v = encode(gb, c.r, c.g, c.b);
            gb.object_palettes_rgb[4 + i] = v;
            gb.object_palettes_rgb[i] = v;
            gb.background_palettes_rgb[i] = v;
        }
        // LCD off color
        gb.background_palettes_rgb[4] = encode(gb, palette[4].r, palette[4].g, palette[4].b);
    }
}

pub fn setRgbEncodeCallback(gb: *GB, callback: gbm.RgbEncodeCallback) void {
    gb.rgb_encode_callback = callback;
    updateDmgPalette(gb);
    var i: u8 = 0;
    while (i < 32) : (i += 1) {
        paletteChanged(gb, true, i * 2);
        paletteChanged(gb, false, i * 2);
    }
}

/// GB_set_color_correction_mode(GB_COLOR_CORRECTION_CORRECT_CURVES)
pub fn setColorCorrectionCorrectCurves(gb: *GB) void {
    if (gb.isCgb()) {
        var i: u8 = 0;
        while (i < 32) : (i += 1) {
            paletteChanged(gb, false, i * 2);
            paletteChanged(gb, true, i * 2);
        }
    }
}

// FIFO functions

inline fn fifoClear(fifo: *Fifo) void {
    fifo.read_end = 0;
    fifo.size = 0;
}

inline fn fifoPop(fifo: *Fifo) *const FifoItem {
    const ret = &fifo.fifo[fifo.read_end];
    fifo.read_end +%= 1;
    fifo.read_end &= gbm.FIFO_LENGTH - 1;
    fifo.size -= 1;
    return ret;
}

fn fifoPushBgRow(fifo: *Fifo, lower_in: u8, upper_in: u8, palette: u8, bg_priority: bool, flip_x: bool) void {
    var lower = lower_in;
    var upper = upper_in;
    fifo.size = 8;
    if (!flip_x) {
        inline for (0..8) |i| {
            fifo.fifo[i] = .{ .pixel = (lower >> 7) | ((upper >> 7) << 1), .palette = palette, .priority = 0, .bg_priority = bg_priority };
            lower <<= 1;
            upper <<= 1;
        }
    } else {
        inline for (0..8) |i| {
            fifo.fifo[i] = .{ .pixel = (lower & 1) | ((upper & 1) << 1), .palette = palette, .priority = 0, .bg_priority = bg_priority };
            lower >>= 1;
            upper >>= 1;
        }
    }
}

fn fifoOverlayObjectRow(fifo: *Fifo, lower_in: u8, upper_in: u8, palette: u8, bg_priority: bool, priority: u8, flip_x: bool) void {
    var lower = lower_in;
    var upper = upper_in;
    while (fifo.size < gbm.FIFO_LENGTH) {
        fifo.fifo[(fifo.read_end + fifo.size) & (gbm.FIFO_LENGTH - 1)] = .{};
        fifo.size += 1;
    }

    const flip_xor: u8 = if (flip_x) 0 else 0x7;

    comptime var i: u8 = 8;
    inline while (i > 0) {
        i -= 1;
        const pixel: u8 = (lower >> 7) | ((upper >> 7) << 1);
        const target = &fifo.fifo[(fifo.read_end +% (i ^ flip_xor)) & (gbm.FIFO_LENGTH - 1)];
        if (pixel != 0 and (target.pixel == 0 or target.priority > priority)) {
            target.pixel = pixel;
            target.palette = palette;
            target.bg_priority = bg_priority;
            target.priority = priority;
        }
        lower <<= 1;
        upper <<= 1;
    }
}

pub fn displayVblank(gb: *GB, vblank_type: u8) void {
    gb.vblank_just_occured = true;
    gb.cycles_since_vblank_callback = 0;
    gb.lcd_disabled_outside_of_vblank = false;

    if (gb.turbo) {
        if (timing.timingSyncTurbo(gb)) {
            if (gb.vblank_callback != null and gb.enable_skipped_frame_vblank_callbacks) {
                gb.vblank_callback.?(gb, gbm.VBLANK_SKIPPED);
            }
            return;
        }
    }

    if (gb.isCgb() and vblank_type == gbm.VBLANK_NORMAL and gb.frame_repeat_countdown > 0 and gb.frame_skip_state == gbm.FRAMESKIP_LCD_TURNED_ON) {
        if (gb.vblank_callback) |cb| cb(gb, gbm.VBLANK_REPEAT);
        timing.timingSync(gb);
        return;
    }

    const is_ppu_stopped = !gb.isCgb() and gb.stopped and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) != 0;

    if (!gb.disable_rendering and (((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) == 0 or is_ppu_stopped) or gb.frame_skip_state == gbm.FRAMESKIP_LCD_TURNED_ON)) {
        // LCD is off, set screen to white or black (if LCD is on in stop mode)
        var color: u32 = 0;
        if (gb.isCgb()) {
            color = convertRgb15(gb, 0x7FFF);
        } else {
            color = if (is_ppu_stopped) gb.background_palettes_rgb[0] else gb.background_palettes_rgb[4];
        }
        const screen = gb.screen.?;
        var i: usize = 0;
        while (i < WIDTH * LINES) : (i += 1) {
            screen[i] = color;
        }
    }

    if (gb.vblank_callback) |cb| cb(gb, vblank_type);
    timing.timingSync(gb);
}

const curve = [32]u8{ 0, 6, 12, 20, 28, 36, 45, 56, 66, 76, 88, 100, 113, 125, 137, 149, 161, 172, 182, 192, 202, 210, 218, 225, 232, 238, 243, 247, 250, 252, 254, 255 };

/// GB_convert_rgb15 with GB_COLOR_CORRECTION_CORRECT_CURVES, CGB-E, no
/// border and no light temperature.
pub fn convertRgb15(gb: *GB, color: u16) u32 {
    const r: u8 = @truncate(color & 0x1F);
    const g: u8 = @truncate((color >> 5) & 0x1F);
    const b: u8 = @truncate((color >> 10) & 0x1F);
    return encode(gb, curve[r], curve[g], curve[b]);
}

pub fn paletteChanged(gb: *GB, background_palette: bool, index: u8) void {
    if (gb.rgb_encode_callback == null or !gb.isCgb()) return;
    const base: usize = if (background_palette) gbm.BG_PAL_OFFSET else gbm.OBJ_PAL_OFFSET;
    const color: u16 = @as(u16, gb.oam[base + (index & ~@as(u8, 1))]) | (@as(u16, gb.oam[base + (index | 1)]) << 8);
    const v = convertRgb15(gb, color);
    if (background_palette) {
        gb.background_palettes_rgb[index / 2] = v;
    } else {
        gb.object_palettes_rgb[index / 2] = v;
    }
}

fn wyCheck(gb: *GB) void {
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) == 0) return;

    var comparison: u8 = gb.current_line;
    if ((!gb.isCgb() or gb.cgb_double_speed) and gb.ly_for_comparison != 0xFF) {
        comparison = @truncate(gb.ly_for_comparison);
    }

    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0 and
        gb.io_registers[gbm.IO_WY] == comparison)
    {
        gb.wy_triggered = true;
    }
}

pub fn statUpdate(gb: *GB) void {
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) == 0) return;
    if (memory.isDmaActive(gb) and (gb.io_registers[gbm.IO_STAT] & 3) == 2) {
        gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
    }

    const previous_interrupt_line = gb.stat_interrupt_line;
    // Set LY=LYC bit
    if (gb.ly_for_comparison != 0xFFFF or (gb.model <= gbm.MODEL_CGB_C and !gb.cgb_double_speed)) {
        if (gb.ly_for_comparison == gb.io_registers[gbm.IO_LYC]) {
            gb.lyc_interrupt_line = true;
            gb.io_registers[gbm.IO_STAT] |= 4;
        } else {
            if (gb.ly_for_comparison != 0xFFFF) {
                gb.lyc_interrupt_line = false;
            }
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 4);
        }
    }

    switch (gb.mode_for_interrupt) {
        0 => gb.stat_interrupt_line = (gb.io_registers[gbm.IO_STAT] & 8) != 0,
        1 => gb.stat_interrupt_line = (gb.io_registers[gbm.IO_STAT] & 0x10) != 0,
        2 => gb.stat_interrupt_line = (gb.io_registers[gbm.IO_STAT] & 0x20) != 0,
        else => gb.stat_interrupt_line = false,
    }

    // User requested a LY=LYC interrupt and the LY=LYC bit is on
    if ((gb.io_registers[gbm.IO_STAT] & 0x40) != 0 and gb.lyc_interrupt_line) {
        gb.stat_interrupt_line = true;
    }

    if (gb.stat_interrupt_line and !previous_interrupt_line) {
        gb.io_registers[gbm.IO_IF] |= 2;
    }
}

pub fn lcdOff(gb: *GB) void {
    gb.cycles_for_line = 0;
    gb.display_state = 0;
    gb.display_cycles = 0;

    if (gb.hdma_on_hblank and (gb.io_registers[gbm.IO_STAT] & 3) != 0) {
        gb.hdma_on = true;
    }

    gb.io_registers[gbm.IO_LY] = 0;
    gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);

    gb.oam_read_blocked = false;
    gb.vram_read_blocked = false;
    gb.oam_write_blocked = false;
    gb.vram_write_blocked = false;
    gb.cgb_palettes_blocked = false;

    gb.current_line = 0;
    gb.ly_for_comparison = 0;

    gb.accessed_oam_row = 0xFF;
    gb.wy_triggered = false;
}

inline fn oamRead(gb: *GB, addr: u8) u8 {
    if (gb.oam_ppu_blocked) {
        return 0xFF;
    }
    if (gb.dma_current_dest <= 0xA0 and gb.dma_current_dest > 0) {
        if (gb.hdma_in_progress) {
            return memory.readOam(gb, @truncate((gb.hdma_current_src & ~@as(u16, 1)) | (addr & 1)));
        }
        if (gb.dma_current_dest != 0xA0) {
            return gb.oam[(gb.dma_current_dest & ~@as(u8, 1)) | (addr & 1)];
        }
    }
    return gb.oam[addr];
}

fn addObjectFromIndex(gb: *GB, index: u8) void {
    if (!memory.isDmaActive(gb) or gb.halted or gb.stopped) {
        gb.mode2_y_bus = oamRead(gb, index * 4);
        gb.mode2_x_bus = oamRead(gb, index * 4 + 1);
    }

    if (gb.n_visible_objs == 10) return;

    if (memory.isDmaActive(gb) and (gb.halted or gb.stopped)) {
        if (gb.model < gbm.MODEL_CGB_E) {
            return;
        }
    }

    if (gb.oam_ppu_blocked) {
        return;
    }

    const height_16 = (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_SIZE) != 0;
    const y: i32 = @as(i32, gb.mode2_y_bus) - 16;
    // This reverse sorts the visible objects by location and priority
    if (y <= gb.current_line and y + @as(i32, if (height_16) 16 else 8) > gb.current_line) {
        var j: usize = 0;
        while (j < gb.n_visible_objs) : (j += 1) {
            if (gb.objects_x[j] <= gb.mode2_x_bus) break;
        }
        const n: usize = gb.n_visible_objs;
        var k: usize = n;
        while (k > j) : (k -= 1) {
            gb.visible_objs[k] = gb.visible_objs[k - 1];
            gb.objects_x[k] = gb.objects_x[k - 1];
            gb.objects_y[k] = gb.objects_y[k - 1];
        }
        gb.visible_objs[j] = index;
        gb.objects_x[j] = gb.mode2_x_bus;
        gb.objects_y[j] = gb.mode2_y_bus;
        gb.n_visible_objs += 1;
    }
}

const empty_item: FifoItem = .{};

fn renderPixelIfPossible(gb: *GB) void {
    var fifo_item: *const FifoItem = undefined;
    var oam_fifo_item: *const FifoItem = undefined;
    var draw_oam = false;
    var bg_enabled = true;
    var bg_priority = false;

    // Rendering (including scrolling adjustment) does not occur as long as an object at x=0 is pending
    if (gb.n_visible_objs != 0 and
        ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_EN) != 0 or gb.isCgb()) and
        gb.objects_x[gb.n_visible_objs - 1] == 0)
    {
        return;
    }

    if (gb.bg_fifo.size == 0) return;

    if (gb.insert_bg_pixel) {
        gb.insert_bg_pixel = false;
        fifo_item = &empty_item;
    } else {
        fifo_item = fifoPop(&gb.bg_fifo);
    }
    bg_priority = fifo_item.bg_priority;

    if (gb.oam_fifo.size != 0) {
        oam_fifo_item = fifoPop(&gb.oam_fifo);
        if (oam_fifo_item.pixel != 0 and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_EN) != 0 and !gb.objects_disabled) {
            draw_oam = true;
            bg_priority = bg_priority or oam_fifo_item.bg_priority;
        }
    }

    // (gb->position_in_line + 16 < 8) is (gb->position_in_line < -8) in unsigned logic
    if (gb.position_in_line +% 16 < 8) {
        if (gb.position_in_line == @as(u8, @bitCast(@as(i8, -17)))) {
            gb.position_in_line = @bitCast(@as(i8, -16));
        } else if ((gb.position_in_line & 7) == (gb.io_registers[gbm.IO_SCX] & 7)) {
            gb.position_in_line = @bitCast(@as(i8, -8));
        } else if (gb.window_is_being_fetched and (gb.position_in_line & 7) == 6 and (gb.io_registers[gbm.IO_SCX] & 7) == 7) {
            gb.position_in_line = @bitCast(@as(i8, -8));
        } else if (gb.position_in_line == @as(u8, @bitCast(@as(i8, -9)))) {
            gb.position_in_line = @bitCast(@as(i8, -16));
            return;
        } else {
            gb.line_has_fractional_scrolling = true;
        }
    }

    gb.window_is_being_fetched = false;

    // Drop pixels for scrollings
    if (gb.position_in_line >= 160 or gb.disable_rendering) {
        gb.position_in_line +%= 1;
        return;
    }

    // Mixing

    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_BG_EN) == 0) {
        if (gb.cgb_mode) {
            bg_priority = false;
        } else {
            bg_enabled = false;
        }
    }

    if (gb.background_disabled) {
        bg_enabled = false;
        fifo_item = &empty_item;
    }

    const dest: *u32 = &gb.screen.?[@as(usize, gb.lcd_x) + @as(usize, gb.current_line) * WIDTH];

    {
        var pixel: u8 = if (bg_enabled) fifo_item.pixel else 0;
        if (pixel != 0 and bg_priority) {
            draw_oam = false;
        }
        if (!gb.cgb_mode) {
            pixel = (gb.io_registers[gbm.IO_BGP] >> @as(u3, @intCast(pixel << 1))) & 3;
        }
        if (gb.cgb_palettes_ppu_blocked) {
            dest.* = encode(gb, 0, 0, 0);
        } else {
            dest.* = gb.background_palettes_rgb[@as(usize, fifo_item.palette) * 4 + pixel];
        }
    }

    if (draw_oam) {
        var pixel: u8 = oam_fifo_item.pixel;
        if (!gb.cgb_mode) {
            pixel = (gb.io_registers[if (oam_fifo_item.palette != 0) gbm.IO_OBP1 else gbm.IO_OBP0] >> @as(u3, @intCast(pixel << 1))) & 3;
        }
        if (gb.cgb_palettes_ppu_blocked) {
            dest.* = encode(gb, 0, 0, 0);
        } else {
            dest.* = gb.object_palettes_rgb[@as(usize, oam_fifo_item.palette) * 4 + pixel];
        }
    }

    gb.position_in_line +%= 1;
    gb.lcd_x +%= 1;
}

inline fn dmaSync(gb: *GB, cycles: *u32) void {
    if (memory.isDmaActive(gb)) {
        var offset: u32 = cycles.* -% @as(u32, @bitCast(gb.display_cycles)); // Time passed in 8MHz ticks
        if (offset != 0) {
            cycles.* = @bitCast(gb.display_cycles);
            if (!gb.cgb_double_speed) {
                offset >>= 1; // Convert to T-cycles
            }
            const old: u32 = gb.dma_cycles;
            gb.dma_cycles = @truncate(offset);
            memory.dmaRun(gb);
            gb.dma_cycles = @truncate(old -% offset);
        }
    }
}

inline fn fetcherYValue(gb: *GB) u8 {
    return if (gb.wx_triggered) gb.window_y else gb.current_line +% gb.io_registers[gbm.IO_SCY];
}

fn vramRead(gb: *GB, addr_in: u16) u8 {
    var addr = addr_in;
    if (gb.vram_ppu_blocked) {
        return 0xFF;
    }
    if (gb.hdma_in_progress) {
        gb.addr_for_hdma_conflict = addr;
        return 0;
    } else if (gb.dma_current_dest <= 0xA0 and gb.dma_current_dest > 0 and (gb.dma_current_src & 0xE000) == 0x8000) {
        // DMAing from VRAM!
        const offset: u16 = 1 - @as(u16, @intFromBool(gb.halted or gb.stopped));
        if (gb.isCgb()) {
            if (gb.dma_ppu_vram_conflict) {
                addr = (gb.dma_ppu_vram_conflict_addr & 0x1FFF) | (addr & 0x2000);
            } else if (gb.dma_cycles_modulo != 0 and !gb.halted and !gb.stopped) {
                addr &= 0x2000;
                addr |= ((gb.dma_current_src -% offset) & 0x1FFF);
            } else {
                addr &= 0x2000 | ((gb.dma_current_src -% offset) & 0x1FFF);
                gb.dma_ppu_vram_conflict_addr = addr;
                gb.dma_ppu_vram_conflict = !gb.halted and !gb.stopped;
            }
        } else {
            addr |= ((gb.dma_current_src -% offset) & 0x1FFF);
        }
        gb.oam[@as(usize, gb.dma_current_dest) - offset] = gb.vram[(addr & 0x1FFF) | (if (gb.cgb_vram_bank) @as(u16, 0x2000) else 0)];
    }
    return gb.vram[addr];
}

const FETCHER_GET_TILE_T1: u8 = 0;
const FETCHER_GET_TILE_T2: u8 = 1;
const FETCHER_GET_TILE_DATA_LOWER_T1: u8 = 2;
const FETCHER_GET_TILE_DATA_LOWER_T2: u8 = 3;
const FETCHER_GET_TILE_DATA_HIGH_T1: u8 = 4;
const FETCHER_GET_TILE_DATA_HIGH_T2: u8 = 5;
const FETCHER_PUSH: u8 = 6;

fn dataForTileSelGlitch(gb: *GB, should_use: *bool, cgb_d_glitch: *bool) u8 {
    should_use.* = true;
    cgb_d_glitch.* = false;

    if (gb.last_tileset) {
        // Not CGB-D
        should_use.* = (gb.current_tile & 0x80) == 0;
        return gb.current_tile;
    }
    return gb.data_for_sel_glitch;
}

pub fn updateWxGlitch(gb: *GB) void {
    if (!gb.isCgb()) return;
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) == 0 or !gb.wy_triggered) {
        gb.cgb_wx_glitch = false;
        return;
    }
    if (gb.io_registers[gbm.IO_WX] == 0) {
        // (gb->position_in_line + 16 <= 8) is (gb->position_in_line <= -8) in unsigned
        gb.cgb_wx_glitch = (gb.position_in_line +% 16 <= 8 or
            (gb.position_in_line == @as(u8, @bitCast(@as(i8, -7))) and gb.line_has_fractional_scrolling));
        return;
    }
    gb.cgb_wx_glitch = (gb.position_in_line +% 7 +% @intFromBool(gb.window_is_being_fetched)) == gb.io_registers[gbm.IO_WX];
}

inline fn tileAddressFor(gb: *GB) u16 {
    var tile_address: u16 = 0;
    if (gb.last_tileset) {
        tile_address = @as(u16, gb.current_tile) * 0x10;
    } else {
        tile_address = @bitCast(@as(i16, @as(i8, @bitCast(gb.current_tile))) * 0x10 + 0x1000);
    }
    if ((gb.current_tile_attributes & 8) != 0) {
        tile_address +%= 0x2000;
    }
    return tile_address;
}

fn advanceFetcherStateMachine(gb: *GB, cycles: *u32) void {
    switch (gb.fetcher_state) {
        FETCHER_GET_TILE_T1 => {
            updateWxGlitch(gb);
            var map: u16 = 0x1800;

            if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) == 0) {
                gb.wx_triggered = false;
            }

            if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_BG_MAP) != 0 and !gb.wx_triggered) {
                map = 0x1C00;
            } else if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_MAP) != 0 and gb.wx_triggered) {
                map = 0x1C00;
            }

            const y = fetcherYValue(gb);
            var x: u8 = 0;
            if (gb.wx_triggered) {
                x = gb.window_tile_x;
            } else if (gb.position_in_line +% 16 < 8) {
                x = gb.io_registers[gbm.IO_SCX] >> 3;
            } else {
                const sub: u32 = @intFromBool(gb.isCgb() and !gb.during_object_fetch);
                x = @truncate(((@as(u32, gb.io_registers[gbm.IO_SCX]) + gb.position_in_line + 8 - sub) / 8) & 0x1F);
            }
            if (gb.model > gbm.MODEL_CGB_C) {
                // This value is cached on the CGB-D and newer, so it cannot be used to mix tiles together
                gb.fetcher_y = y;
            }
            gb.last_tile_index_address = map + x + @as(u16, y / 8) * 32;
            gb.fetcher_state += 1;
        },
        FETCHER_GET_TILE_T2 => {
            if (gb.cgb_wx_glitch) {
                gb.fetcher_state += 1;
                return;
            }
            dmaSync(gb, cycles);
            gb.current_tile = vramRead(gb, gb.last_tile_index_address);
            if (gb.isCgb()) {
                // The CGB actually accesses both the tile index AND the attributes in the same T-cycle.
                gb.current_tile_attributes = vramRead(gb, gb.last_tile_index_address + 0x2000);
            }
            gb.fetcher_state += 1;
        },
        FETCHER_GET_TILE_DATA_LOWER_T1 => {
            updateWxGlitch(gb);

            var y_flip: u8 = 0;
            const y: u8 = if (gb.model > gbm.MODEL_CGB_C) gb.fetcher_y else fetcherYValue(gb);

            gb.last_tileset = (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_TILE_SEL) != 0;
            const tile_address = tileAddressFor(gb);
            if ((gb.current_tile_attributes & 0x40) != 0) {
                y_flip = 0x7;
            }
            gb.last_tile_data_address = tile_address +% @as(u16, (y & 7) ^ y_flip) * 2;
            gb.fetcher_state += 1;
        },
        FETCHER_GET_TILE_DATA_LOWER_T2 => {
            if (gb.cgb_wx_glitch) {
                gb.current_tile_data[0] = gb.current_tile_data[1];
                gb.fetcher_state += 1;
                return;
            }
            dmaSync(gb, cycles);
            var use_glitched = false;
            var cgb_d_glitch = false;
            if (gb.tile_sel_glitch) {
                gb.current_tile_data[0] = dataForTileSelGlitch(gb, &use_glitched, &cgb_d_glitch);
            }
            if (!use_glitched) {
                gb.current_tile_data[0] = vramRead(gb, gb.last_tile_data_address);
            }
            if (gb.last_tileset and gb.tile_sel_glitch) {
                gb.data_for_sel_glitch = vramRead(gb, gb.last_tile_data_address);
            } else if (cgb_d_glitch) {
                gb.data_for_sel_glitch = vramRead(gb, gb.last_tile_data_address & ~@as(u16, 0x1000));
            }
            gb.fetcher_state += 1;
        },
        FETCHER_GET_TILE_DATA_HIGH_T1 => {
            updateWxGlitch(gb);

            const y: u8 = if (gb.model > gbm.MODEL_CGB_C) gb.fetcher_y else fetcherYValue(gb);

            gb.last_tileset = (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_TILE_SEL) != 0;
            const tile_address = tileAddressFor(gb);
            var y_flip: u8 = 0;
            if ((gb.current_tile_attributes & 0x40) != 0) {
                y_flip = 0x7;
            }
            gb.last_tile_data_address = tile_address +% @as(u16, (y & 7) ^ y_flip) * 2 +% 1;
            gb.fetcher_state += 1;
        },
        FETCHER_GET_TILE_DATA_HIGH_T2 => {
            if (gb.cgb_wx_glitch) {
                gb.current_tile_data[1] = gb.current_tile_data[0];
                gb.fetcher_state += 1;
                if (gb.wx_triggered) {
                    gb.window_tile_x +%= 1;
                    gb.window_tile_x &= 0x1F;
                }
                return;
            }
            dmaSync(gb, cycles);
            var use_glitched = false;
            var cgb_d_glitch = false;
            if (gb.tile_sel_glitch) {
                gb.current_tile_data[1] = dataForTileSelGlitch(gb, &use_glitched, &cgb_d_glitch);
                if (cgb_d_glitch) {
                    gb.last_tile_data_address -%= 1;
                }
            }
            if (!use_glitched) {
                gb.current_tile_data[1] = vramRead(gb, gb.last_tile_data_address);
                gb.data_for_sel_glitch = gb.current_tile_data[1];
            }
            if (gb.last_tileset and gb.tile_sel_glitch) {
                gb.data_for_sel_glitch = vramRead(gb, gb.last_tile_data_address);
            } else if (cgb_d_glitch) {
                gb.data_for_sel_glitch = vramRead(gb, (@as(u16, @intFromBool(gb.tile_sel_glitch)) & ~@as(u16, 0x1000)) + 1);
            }
            if (gb.wx_triggered) {
                gb.window_tile_x +%= 1;
                gb.window_tile_x &= 0x1F;
            }
            fetcherPush(gb);
        },
        else => fetcherPush(gb),
    }
}

inline fn fetcherPush(gb: *GB) void {
    gb.fetcher_state = FETCHER_PUSH;
    if (gb.bg_fifo.size > 0) return;

    if (gb.wy_triggered and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) == 0 and !gb.isCgb() and !gb.disable_window_pixel_insertion_glitch) {
        // See https://github.com/LIJI32/SameBoy/issues/278 for documentation
        var logical_position: u8 = gb.position_in_line +% 7;
        if (logical_position > 167) {
            logical_position = 0;
        }
        if (gb.io_registers[gbm.IO_WX] == logical_position) {
            gb.bg_fifo.read_end -%= 1;
            gb.bg_fifo.read_end &= gbm.FIFO_LENGTH - 1;
            gb.bg_fifo.fifo[gb.bg_fifo.read_end] = .{};
            gb.bg_fifo.size = 1;
            return;
        }
    }

    fifoPushBgRow(&gb.bg_fifo, gb.current_tile_data[0], gb.current_tile_data[1], gb.current_tile_attributes & 7, (gb.current_tile_attributes & 0x80) != 0, (gb.current_tile_attributes & 0x20) != 0);
    gb.fetcher_state = FETCHER_GET_TILE_T1;
}

fn getObjectLineAddress(gb: *GB, y: u8, tile: u8, flags: u8) u16 {
    const height_16 = (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_SIZE) != 0;
    var tile_y: u8 = (gb.current_line -% y) & (if (height_16) @as(u8, 0xF) else 7);

    if ((flags & 0x40) != 0) { // Flip Y
        tile_y ^= if (height_16) @as(u8, 0xF) else 7;
    }

    var line_address: u16 = @as(u16, if (height_16) tile & 0xFE else tile) * 0x10 + @as(u16, tile_y) * 2;

    if (gb.cgb_mode and (flags & 0x8) != 0) { // Use VRAM bank 2
        line_address += 0x2000;
    }
    return line_address;
}

inline fn flip(x_in: u8) u8 {
    var x = x_in;
    x = (x & 0xF0) >> 4 | (x & 0x0F) << 4;
    x = (x & 0xCC) >> 2 | (x & 0x33) << 2;
    x = (x & 0xAA) >> 1 | (x & 0x55) << 1;
    return x;
}

const TileData = struct { attributes: u8, data0: u8, data1: u8 };

inline fn getTileData(gb: *GB, tile_x: u8, y: u8, map: u16) TileData {
    const idx: usize = @as(usize, map) + (tile_x & 0x1F) + @as(usize, y / 8) * 32;
    const current_tile = gb.vram[idx];
    const attributes: u8 = if (gb.isCgb()) gb.vram[0x2000 + idx] else 0;

    var tile_address: u16 = 0;
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_TILE_SEL) != 0) {
        tile_address = @as(u16, current_tile) * 0x10;
    } else {
        tile_address = @bitCast(@as(i16, @as(i8, @bitCast(current_tile))) * 0x10 + 0x1000);
    }
    if ((attributes & 8) != 0) {
        tile_address +%= 0x2000;
    }
    var y_flip: u8 = 0;
    if ((attributes & 0x40) != 0) {
        y_flip = 0x7;
    }

    var data0 = gb.vram[tile_address + @as(u16, (y & 7) ^ y_flip) * 2];
    var data1 = gb.vram[tile_address + @as(u16, (y & 7) ^ y_flip) * 2 + 1];

    if ((attributes & 0x20) != 0) {
        data0 = flip(data0);
        data1 = flip(data1);
    }
    return .{ .attributes = attributes, .data0 = data0, .data1 = data1 };
}

const ObjPixel = struct {
    pixel: u8 = 0,
    priority: u8 = 0,
    palette: u8 = 0,
    bg_priority: bool = false,
};

const empty_object_buffer: [(160 + 16)]ObjPixel = @splat(.{});

fn renderLine(gb: *GB) void {
    if (gb.disable_rendering) return;
    const screen = gb.screen orelse return;
    if (gb.current_line > 144) return; // Corrupt save state

    var _object_buffer: [160 + 16]ObjPixel = undefined;
    var object_buffer: []const ObjPixel = undefined;

    if (gb.n_visible_objs != 0 and !gb.objects_disabled and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_EN) != 0) {
        _object_buffer = @splat(.{});
        object_buffer = &_object_buffer;

        while (gb.n_visible_objs != 0) {
            const object_index: usize = gb.visible_objs[gb.n_visible_objs - 1];
            const priority: u8 = if (gb.object_priority == gbm.OBJECT_PRIORITY_X) 0 else @intCast(object_index);
            const obj_y = gb.oam[object_index * 4];
            const obj_x = gb.oam[object_index * 4 + 1];
            const obj_tile = gb.oam[object_index * 4 + 2];
            const obj_flags = gb.oam[object_index * 4 + 3];
            gb.n_visible_objs -= 1;

            const line_address = getObjectLineAddress(gb, obj_y, obj_tile, obj_flags);
            var data0 = gb.vram[line_address];
            var data1 = gb.vram[line_address + 1];
            if (gb.n_visible_objs == 0) {
                gb.data_for_sel_glitch = data1;
            }
            if ((obj_flags & 0x20) != 0) {
                data0 = flip(data0);
                data1 = flip(data1);
            }

            if (obj_x >= 168) {
                continue;
            }
            var pi: usize = obj_x;
            inline for (0..8) |_| {
                const pixel: u8 = (data0 >> 7) | ((data1 >> 7) << 1);
                data0 <<= 1;
                data1 <<= 1;
                const p = &_object_buffer[pi];
                if (pixel != 0 and (p.pixel == 0 or priority < p.priority)) {
                    p.pixel = pixel;
                    p.priority = priority;
                    if (gb.cgb_mode) {
                        p.palette = obj_flags & 0x7;
                    } else {
                        p.palette = (obj_flags & 0x10) >> 4;
                    }
                    p.bg_priority = (obj_flags & 0x80) != 0;
                }
                pi += 1;
            }
        }
    } else {
        object_buffer = &empty_object_buffer;
    }

    var p: usize = WIDTH * @as(usize, gb.current_line);
    var obp: usize = 8;

    if (gb.background_disabled or (!gb.cgb_mode and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_BG_EN) == 0)) {
        const bg = gb.background_palettes_rgb[if (gb.cgb_mode) 0 else (gb.io_registers[gbm.IO_BGP] & 3)];
        var i: usize = 160;
        while (i > 0) : (i -= 1) {
            const ob = object_buffer[obp];
            if (ob.pixel != 0) {
                var pixel = ob.pixel;
                if (!gb.cgb_mode) {
                    pixel = (gb.io_registers[gbm.IO_OBP0 + ob.palette] >> @as(u3, @intCast(pixel << 1))) & 3;
                }
                screen[p] = gb.object_palettes_rgb[pixel + @as(usize, ob.palette & 7) * 4];
            } else {
                screen[p] = bg;
            }
            p += 1;
            obp += 1;
        }
        return;
    }

    var pixels: u32 = 0;
    var tile_x: u8 = gb.io_registers[gbm.IO_SCX] / 8;
    const fractional_scroll: u32 = gb.io_registers[gbm.IO_SCX] & 7;
    var map: u16 = 0x1800;
    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_BG_MAP) != 0) {
        map = 0x1C00;
    }
    var y: u8 = gb.current_line +% gb.io_registers[gbm.IO_SCY];
    var td = getTileData(gb, tile_x, y, map);

    const Pix = struct {
        inline fn doPixel(g: *GB, scr: [*]u32, pp: *usize, ob_buf: []const ObjPixel, obpp: *usize, t: *TileData, px: *u32) void {
            var pixel: u8 = (t.data0 >> 7) | ((t.data1 >> 7) << 1);
            t.data0 <<= 1;
            t.data1 <<= 1;
            const ob = ob_buf[obpp.*];
            if (ob.pixel != 0 and (pixel == 0 or !(ob.bg_priority or (t.attributes & 0x80) != 0) or (g.io_registers[gbm.IO_LCDC] & gbm.LCDC_BG_EN) == 0)) {
                pixel = ob.pixel;
                if (!g.cgb_mode) {
                    pixel = (g.io_registers[gbm.IO_OBP0 + ob.palette] >> @as(u3, @intCast(pixel << 1))) & 3;
                }
                scr[pp.*] = g.object_palettes_rgb[pixel + @as(usize, ob.palette & 7) * 4];
            } else {
                if (!g.cgb_mode) {
                    pixel = (g.io_registers[gbm.IO_BGP] >> @as(u3, @intCast(pixel << 1))) & 3;
                }
                scr[pp.*] = g.background_palettes_rgb[pixel + @as(usize, t.attributes & 7) * 4];
            }
            pp.* += 1;
            px.* += 1;
            obpp.* += 1;
        }
    };

    // First 1-8 pixels
    td.data0 = @truncate(@as(u32, td.data0) << @as(u5, @intCast(fractional_scroll)));
    td.data1 = @truncate(@as(u32, td.data1) << @as(u5, @intCast(fractional_scroll)));
    var check_window = gb.wy_triggered and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0;
    var first = true;
    restart: while (true) {
        if (first) {
            first = false;
            var i: u32 = fractional_scroll;
            while (i < 8) : (i += 1) {
                if (check_window and gb.io_registers[gbm.IO_WX] == pixels + 7) {
                    // activate_window
                    check_window = false;
                    map = if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_MAP) != 0) 0x1C00 else 0x1800;
                    tile_x = 0xFF;
                    gb.window_y +%= 1;
                    y = gb.window_y;
                    break;
                }
                Pix.doPixel(gb, screen, &p, object_buffer, &obp, &td, &pixels);
            }
        }
        tile_x +%= 1;

        while (pixels < 160 - 8) {
            td = getTileData(gb, tile_x, y, map);
            var i: u32 = 0;
            while (i < 8) : (i += 1) {
                if (check_window and gb.io_registers[gbm.IO_WX] == pixels + 7) {
                    check_window = false;
                    map = if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_MAP) != 0) 0x1C00 else 0x1800;
                    tile_x = 0xFF;
                    gb.window_y +%= 1;
                    y = gb.window_y;
                    continue :restart;
                }
                Pix.doPixel(gb, screen, &p, object_buffer, &obp, &td, &pixels);
            }
            tile_x +%= 1;
        }

        gb.fetcher_state = @truncate((160 - pixels) & 7);
        td = getTileData(gb, tile_x, y, map);
        while (pixels < 160) {
            if (check_window and gb.io_registers[gbm.IO_WX] == pixels + 7) {
                check_window = false;
                map = if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_MAP) != 0) 0x1C00 else 0x1800;
                tile_x = 0xFF;
                gb.window_y +%= 1;
                y = gb.window_y;
                continue :restart;
            }
            Pix.doPixel(gb, screen, &p, object_buffer, &obp, &td, &pixels);
        }
        tile_x +%= 1;
        break;
    }

    const last = getTileData(gb, tile_x, y, map);
    gb.current_tile_data[0] = last.data0;
    gb.current_tile_data[1] = last.data1;
}

inline fn mode3BatchingLength(gb: *GB) u16 {
    if (gb.position_in_line != @as(u8, @bitCast(@as(i8, -16)))) return 0;
    if (gb.hdma_on) return 0;
    if (gb.stopped) return 0;
    if (memory.isDmaActive(gb)) return 0;
    if (gb.wx_triggered) return 0;
    if (gb.wy_triggered) {
        if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0) {
            if (gb.io_registers[gbm.IO_WX] < 7 or gb.io_registers[gbm.IO_WX] == 166 or gb.io_registers[gbm.IO_WX] == 167) {
                return 0;
            }
        } else {
            if (gb.io_registers[gbm.IO_WX] < 167 and !gb.isCgb()) {
                return 0;
            }
        }
    }

    // No objects or window, timing is trivial
    if (gb.n_visible_objs == 0 and !(gb.wy_triggered and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0)) return 167 + @as(u16, gb.io_registers[gbm.IO_SCX] & 7);

    if (gb.hdma_on_hblank) return 0;

    // No HBlank interrupt
    if ((gb.io_registers[gbm.IO_STAT] & 0x8) == 0) return 300;
    // No STAT interrupt requested
    if ((gb.interrupt_enable & 2) == 0) return 300;

    return 0;
}

inline fn xForObjectMatch(gb: *GB) u8 {
    const ret: u8 = gb.position_in_line +% 8;
    if (ret > @as(u8, @bitCast(@as(i8, -16)))) return 0;
    return ret;
}

fn updateFrameParity(gb: *GB) void {
    if (gb.model <= gbm.MODEL_CGB_E) {
        gb.is_odd_frame = !gb.is_odd_frame;
    } else {
        while (gb.frame_parity_ticks > gbm.LCDC_PERIOD * 2) {
            gb.frame_parity_ticks -= gbm.LCDC_PERIOD * 2;
            gb.is_odd_frame = !gb.is_odd_frame;
        }
    }
}

pub inline fn displaySync(gb: *GB) void {
    displayRun(gb, 0, true);
}

inline fn neg(comptime v: i8) u8 {
    return @bitCast(v);
}

// Virtual states (loop heads and goto targets) of the display state
// machine. They are never stored in display_state; the real resume points
// keep SameBoy's numbers (1-43).
const S_START = 0;
const S_LCD_OFF_LOOP = 100;
const S_LINE0 = 101;
const S_MODE3_START = 102;
const S_LINE_LOOP = 104;
const S_LINE_BODY = 105;
const S_OAM_LOOP = 107;
const S_AFTER_OAM = 108;
const S_SKIP_SLOW_MODE3 = 109;
const S_MODE3_LOOP = 110;
const S_WINDOW_ACTIVATED = 111;
const S_AFTER_WINDOW = 112;
const S_OBJ_LOOP = 113;
const S_FETCH_WAIT = 114;
const S_ABORT_FETCH = 115;
const S_VBLANK_LOOP = 116;
const S_LINE_END = 117;
const S_OAM_NEXT = 118;

pub fn displayRun(gb: *GB, cycles_in: u32, force_in: bool) void {
    var cycles = cycles_in;
    var force = force_in;
    if (gb.wy_triggered) {
        gb.wy_check_scheduled = false;
    } else if (gb.wy_check_scheduled) {
        force = true;
        var cycles_to_check: u32 = undefined;
        if (gb.cgb_double_speed) {
            cycles_to_check = 8 - ((gb.wy_check_modulo +% 6) & 7);
        } else if (gb.isCgb()) {
            cycles_to_check = 8 - ((gb.wy_check_modulo +% 0) & 7);
        } else {
            cycles_to_check = 8 - ((gb.wy_check_modulo +% 2) & 7);
        }

        if (cycles >= cycles_to_check) {
            gb.wy_check_scheduled = false;
            displayRun(gb, cycles_to_check, true);
            wyCheck(gb);
            if (gb.display_state == 21 and gb.isCgb() and !gb.cgb_double_speed) {
                gb.wy_just_checked = true;
            }
            cycles -= cycles_to_check;
        }
    }

    if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) != 0 and
        @as(i32, @bitCast(@as(u32, gb.cycles_for_line) * 2 +% cycles +% @as(u32, @bitCast(gb.display_cycles)))) > LINE_LENGTH * 2)
    {
        const first_batch: u32 = @bitCast(@as(i32, LINE_LENGTH * 2) - @as(i32, gb.cycles_for_line) * 2 +% gb.display_cycles);
        displayRun(gb, first_batch, force);
        cycles -%= first_batch;
        if (gb.display_state == 22) {
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.mode_for_interrupt = 0;
            statUpdate(gb);
        }
        gb.display_state = 9;
        gb.display_cycles = 0;
    }
    if (gb.delayed_glitch_hblank_interrupt and cycles != 0 and gb.current_line < LINES) {
        gb.delayed_glitch_hblank_interrupt = false;
        gb.mode_for_interrupt = 0;
        statUpdate(gb);
        gb.mode_for_interrupt = 3;
    }
    gb.cycles_since_vblank_callback +%= cycles / 2;

    gb.frame_parity_ticks +%= cycles;
    gb.wy_check_modulo +%= @truncate(cycles);

    if (cycles < gb.frame_repeat_countdown) {
        gb.frame_repeat_countdown -= cycles;
    } else {
        gb.frame_repeat_countdown = 0;
    }

    // The PPU does not advance while in STOP mode on the DMG
    if (gb.stopped and !gb.isCgb()) {
        if (gb.cycles_since_vblank_callback >= gbm.LCDC_PERIOD) {
            displayVblank(gb, gbm.VBLANK_ARTIFICIAL);
        }
        return;
    }

    // GB_BATCHABLE_STATE_MACHINE(gb, display, cycles, 2, !force)
    const allow_batching = !force;
    gb.display_cycles +%= @bitCast(cycles);
    if (gb.display_cycles <= 0) {
        return;
    }

    sw: switch (gb.display_state) {
        S_START => {
            gb.wy_check_modulo = @truncate(cycles);
            gb.wy_just_checked = false;

            if ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_ENABLE) == 0) {
                continue :sw S_LCD_OFF_LOOP;
            }

            if (!gb.isCgb()) {
                if (sleep(gb, 23, 1)) return;
            }
            continue :sw S_LINE0;
        },
        S_LCD_OFF_LOOP => {
            if (gb.cycles_since_vblank_callback < gbm.LCDC_PERIOD) {
                if (sleep(gb, 1, gbm.LCDC_PERIOD - gb.cycles_since_vblank_callback)) return;
            }
            continue :sw 1;
        },
        1 => {
            updateFrameParity(gb);
            displayVblank(gb, gbm.VBLANK_LCD_OFF);
            continue :sw S_LCD_OFF_LOOP;
        },
        23 => continue :sw S_LINE0,
        S_LINE0 => {
            // Handle mode 2 on the very first line 0
            gb.current_line = 0;
            gb.window_y = 0xFF;
            gb.wy_triggered = false;
            gb.position_in_line = neg(-16);
            gb.line_has_fractional_scrolling = false;

            gb.ly_for_comparison = 0;
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.mode_for_interrupt = 0xFF;
            gb.oam_read_blocked = false;
            gb.vram_read_blocked = false;
            gb.oam_write_blocked = false;
            gb.vram_write_blocked = false;
            gb.cgb_palettes_blocked = false;
            gb.cycles_for_line = MODE2_LENGTH - 4;
            statUpdate(gb);
            if (sleep(gb, 2, MODE2_LENGTH - 4)) return;
            continue :sw 2;
        },
        2 => {
            gb.oam_write_blocked = true;
            gb.cycles_for_line += 2;
            statUpdate(gb);
            if (sleep(gb, 34, 2)) return;
            continue :sw 34;
        },
        34 => {
            gb.n_visible_objs = 0;
            gb.orig_n_visible_objs = 0;
            gb.cycles_for_line += 8; // Mode 0 is shorter on the first line 0, so we augment cycles_for_line by 8 extra cycles.

            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.io_registers[gbm.IO_STAT] |= 3;
            gb.mode_for_interrupt = 3;

            gb.oam_write_blocked = true;
            gb.oam_read_blocked = true;
            gb.vram_read_blocked = gb.cgb_double_speed;
            gb.vram_write_blocked = gb.cgb_double_speed;
            if (!gb.isCgb()) {
                gb.vram_read_blocked = true;
                gb.vram_write_blocked = true;
            }
            gb.cycles_for_line += 2;
            if (sleep(gb, 37, 2)) return;
            continue :sw 37;
        },
        37 => {
            gb.cgb_palettes_blocked = true;
            gb.cycles_for_line += 3;
            if (sleep(gb, 38, 3)) return;
            continue :sw 38;
        },
        38 => {
            gb.vram_read_blocked = true;
            gb.vram_write_blocked = true;
            gb.wx_triggered = false;
            continue :sw S_MODE3_START;
        },
        // Mode 3 abort, state 9
        9 => {
            if (gb.current_line < LINES and !gb.disable_rendering) {
                const screen = gb.screen.?;
                const color: u32 = if (gb.isCgb()) convertRgb15(gb, 0x7FFF) else gb.background_palettes_rgb[4];
                var dest: usize = @as(usize, gb.lcd_x) + @as(usize, gb.current_line) * WIDTH;
                while (gb.lcd_x < 160) {
                    screen[dest] = color;
                    dest += 1;
                    gb.lcd_x += 1;
                }
            }
            gb.n_visible_objs = gb.orig_n_visible_objs;
            gb.current_line +%= 1;
            wyCheck(gb);
            gb.cycles_for_line = 0;
            if (gb.current_line != LINES) {
                gb.cycles_for_line = 2;
                if (sleep(gb, 28, 2)) return;
                continue :sw 28;
            } else {
                if (gb.position_in_line >= 156 and gb.position_in_line < neg(-16)) {
                    gb.delayed_glitch_hblank_interrupt = true;
                }
                gb.position_in_line = neg(-16);
                gb.line_has_fractional_scrolling = false;
                continue :sw S_LINE_LOOP;
            }
        },
        28 => {
            gb.io_registers[gbm.IO_LY] = gb.current_line;
            if (gb.position_in_line >= 156 and gb.position_in_line < neg(-16)) {
                gb.delayed_glitch_hblank_interrupt = true;
            }
            statUpdate(gb);
            gb.position_in_line = neg(-15);
            continue :sw S_MODE3_START;
        },
        // Lines 0 - 143
        S_LINE_LOOP => {
            if (gb.current_line < LINES) continue :sw S_LINE_BODY;
            continue :sw S_VBLANK_LOOP;
        },
        S_LINE_BODY => {
            wyCheck(gb);

            gb.oam_write_blocked = gb.isCgb() and !gb.cgb_double_speed;
            gb.accessed_oam_row = 0;

            if (sleep(gb, 35, 2)) return;
            continue :sw 35;
        },
        35 => {
            gb.oam_write_blocked = gb.isCgb();
            if (sleep(gb, 6, 1)) return;
            continue :sw 6;
        },
        6 => {
            gb.io_registers[gbm.IO_LY] = gb.current_line;
            gb.oam_read_blocked = !gb.cgb_double_speed or gb.model >= gbm.MODEL_CGB_D;
            gb.ly_for_comparison = if (gb.current_line != 0) 0xFFFF else 0;

            // The OAM STAT interrupt occurs 1 T-cycle before STAT actually changes, except on line 0.
            if (gb.current_line != 0) {
                gb.mode_for_interrupt = 2;
                gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            } else if (!gb.isCgb()) {
                gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            }
            statUpdate(gb);

            if (sleep(gb, 7, 1)) return;
            continue :sw 7;
        },
        7 => {
            gb.oam_read_blocked = true;
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.io_registers[gbm.IO_STAT] |= 2;
            gb.mode_for_interrupt = 2;
            gb.oam_write_blocked = true;
            gb.ly_for_comparison = gb.current_line;
            wyCheck(gb);

            statUpdate(gb);
            gb.mode_for_interrupt = 0xFF;
            statUpdate(gb);
            gb.n_visible_objs = 0;
            gb.orig_n_visible_objs = 0;

            if (!memory.isDmaActive(gb) and !gb.oam_ppu_blocked) {
                continue :sw 5;
            }
            gb.oam_search_index = 0;
            continue :sw S_OAM_LOOP;
        },
        5 => {
            // GB_BATCHPOINT(gb, display, 5, 80)
            if (allow_batching and gb.display_cycles < 80 * 2) {
                gb.display_state = 5;
                return;
            }
            gb.oam_search_index = 0;
            continue :sw S_OAM_LOOP;
        },
        S_OAM_LOOP => {
            if (gb.oam_search_index < 40) {
                if (gb.isCgb()) {
                    addObjectFromIndex(gb, gb.oam_search_index);
                    // The CGB does not care about the accessed OAM row as there's no OAM bug
                }
                if (sleep(gb, 8, 2)) return;
                continue :sw 8;
            }
            continue :sw S_AFTER_OAM;
        },
        8 => {
            if (!gb.isCgb()) {
                addObjectFromIndex(gb, gb.oam_search_index);
                gb.accessed_oam_row = (gb.oam_search_index & ~@as(u8, 1)) * 4 + 8;
            }
            if (gb.oam_search_index == 37) {
                gb.vram_read_blocked = !gb.isCgb();
                gb.vram_write_blocked = false;
                gb.cgb_palettes_blocked = false;
                gb.oam_write_blocked = gb.isCgb();
            }
            continue :sw S_OAM_NEXT;
        },
        S_OAM_NEXT => {
            gb.oam_search_index += 1;
            continue :sw S_OAM_LOOP;
        },
        S_AFTER_OAM => {
            gb.cycles_for_line = MODE2_LENGTH + 4;
            gb.orig_n_visible_objs = gb.n_visible_objs;
            gb.accessed_oam_row = 0xFF;
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.io_registers[gbm.IO_STAT] |= 3;
            gb.mode_for_interrupt = 3;
            gb.vram_read_blocked = true;
            gb.vram_write_blocked = true;
            gb.cgb_palettes_blocked = false;
            gb.oam_write_blocked = true;
            gb.oam_read_blocked = true;

            statUpdate(gb);

            gb.cycles_for_line += 3;
            if (sleep(gb, 10, 3)) return;
            continue :sw 10;
        },
        10 => {
            gb.cgb_palettes_blocked = true;
            gb.cycles_for_line += 2;
            if (sleep(gb, 32, 2)) return;
            continue :sw 32;
        },
        32 => continue :sw S_MODE3_START,
        S_MODE3_START => {
            gb.disable_window_pixel_insertion_glitch = false;

            fifoClear(&gb.bg_fifo);
            fifoClear(&gb.oam_fifo);
            // Fill the FIFO with 8 pixels of "junk", it's going to be dropped anyway.
            fifoPushBgRow(&gb.bg_fifo, 0, 0, 0, false, false);
            gb.lcd_x = 0;

            // The actual rendering cycle
            gb.fetcher_state = FETCHER_GET_TILE_T1;
            gb.mode3_batching_length = mode3BatchingLength(gb);
            if (gb.mode3_batching_length != 0) {
                continue :sw 3;
            }
            continue :sw S_MODE3_LOOP;
        },
        3 => {
            // GB_BATCHPOINT(gb, display, 3, gb->mode3_batching_length)
            if (allow_batching and gb.display_cycles < @as(i32, gb.mode3_batching_length) * 2) {
                gb.display_state = 3;
                return;
            }
            if (@divTrunc(gb.display_cycles, 2) >= gb.mode3_batching_length) {
                // Successfully batched!
                gb.position_in_line = 160;
                gb.lcd_x = 160;
                gb.cycles_for_line += gb.mode3_batching_length;
                renderLine(gb);
                if (sleep(gb, 4, gb.mode3_batching_length)) return;
                continue :sw 4;
            }
            continue :sw S_MODE3_LOOP;
        },
        4 => continue :sw S_SKIP_SLOW_MODE3,
        S_MODE3_LOOP => {
            // Handle window
            gb.wx_166_interrupt_glitch = false;
            if (gb.wy_just_checked) {
                gb.wy_just_checked = false;
            } else if (!gb.wx_triggered and gb.wy_triggered and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0) {
                var should_activate_window = false;
                if (gb.io_registers[gbm.IO_WX] == 0) {
                    if (gb.position_in_line == neg(-7)) {
                        should_activate_window = true;
                    } else if (gb.position_in_line == neg(-16) and (gb.io_registers[gbm.IO_SCX] & 7) != 0) {
                        should_activate_window = true;
                    } else if (gb.position_in_line >= neg(-15) and gb.position_in_line <= neg(-8)) {
                        should_activate_window = true;
                    }
                } else if (gb.io_registers[gbm.IO_WX] < 166 + @as(u16, @intFromBool(gb.isCgb()))) {
                    if (gb.io_registers[gbm.IO_WX] == gb.position_in_line +% 7) {
                        should_activate_window = true;
                    } else if (!gb.isCgb() and gb.io_registers[gbm.IO_WX] == gb.position_in_line +% 6 and !gb.wx_just_changed) {
                        should_activate_window = true;
                        // LCD-PPU horizontal desync! It only appears to happen on DMGs, but not all of them.
                        if ((gb.model & gbm.MODEL_FAMILY_MASK) == gbm.MODEL_DMG_FAMILY) {
                            if (gb.lcd_x > 0) {
                                gb.lcd_x -= 1;
                            }
                        }
                    }
                }

                if (should_activate_window) {
                    gb.window_y +%= 1;
                    gb.window_tile_x = 0;
                    fifoClear(&gb.bg_fifo);
                    if (gb.io_registers[gbm.IO_WX] == 0 and (gb.io_registers[gbm.IO_SCX] & 7) != 0 and !gb.isCgb()) {
                        gb.cycles_for_line += 1;
                        if (sleep(gb, 42, 1)) return;
                        continue :sw 42;
                    } else if (gb.io_registers[gbm.IO_WX] == 166) {
                        gb.wx_166_interrupt_glitch = true;
                    }
                    continue :sw S_WINDOW_ACTIVATED;
                } else if (!gb.isCgb() and gb.io_registers[gbm.IO_WX] == 166 and gb.io_registers[gbm.IO_WX] == gb.position_in_line +% 7) {
                    gb.window_y +%= 1;
                }
            }
            continue :sw S_AFTER_WINDOW;
        },
        42 => continue :sw S_WINDOW_ACTIVATED,
        S_WINDOW_ACTIVATED => {
            gb.wx_triggered = true;
            gb.fetcher_state = FETCHER_GET_TILE_T1;
            gb.window_is_being_fetched = true;
            continue :sw S_AFTER_WINDOW;
        },
        S_AFTER_WINDOW => {
            if (gb.io_registers[gbm.IO_WX] == gb.position_in_line +% 7 and
                (!gb.isCgb() or gb.io_registers[gbm.IO_WX] == 0) and
                gb.wx_triggered and !gb.window_is_being_fetched and
                gb.fetcher_state == FETCHER_GET_TILE_T1 and
                gb.bg_fifo.size == 8)
            {
                // Insert a pixel right at the FIFO's end
                gb.insert_bg_pixel = true;
            }

            // Handle objects
            while (gb.n_visible_objs != 0 and
                gb.objects_x[gb.n_visible_objs - 1] < xForObjectMatch(gb))
            {
                gb.n_visible_objs -= 1;
            }

            gb.during_object_fetch = true;
            continue :sw S_OBJ_LOOP;
        },
        S_OBJ_LOOP => {
            if (gb.n_visible_objs != 0 and
                ((gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_OBJ_EN) != 0 or gb.isCgb()) and
                gb.objects_x[gb.n_visible_objs - 1] == xForObjectMatch(gb))
            {
                continue :sw S_FETCH_WAIT;
            }
            continue :sw S_ABORT_FETCH;
        },
        S_FETCH_WAIT => {
            if (gb.fetcher_state < FETCHER_GET_TILE_DATA_HIGH_T2 or gb.bg_fifo.size == 0) {
                advanceFetcherStateMachine(gb, &cycles);
                gb.cycles_for_line += 1;
                if (sleep(gb, 27, 1)) return;
                continue :sw 27;
            }

            advanceFetcherStateMachine(gb, &cycles);
            gb.cycles_for_line += 1;
            if (sleep(gb, 41, 1)) return;
            continue :sw 41;
        },
        27 => {
            if (gb.object_fetch_aborted) {
                continue :sw S_ABORT_FETCH;
            }
            continue :sw S_FETCH_WAIT;
        },
        41 => {
            if (gb.object_fetch_aborted) {
                continue :sw S_ABORT_FETCH;
            }

            advanceFetcherStateMachine(gb, &cycles);
            dmaSync(gb, &cycles);
            gb.mode2_y_bus = oamRead(gb, gb.visible_objs[gb.n_visible_objs - 1] * 4 + 2);
            gb.mode2_x_bus = oamRead(gb, gb.visible_objs[gb.n_visible_objs - 1] * 4 + 3); // object_flags

            gb.cycles_for_line += 2;
            if (sleep(gb, 20, 2)) return;
            continue :sw 20;
        },
        20 => {
            if (gb.object_fetch_aborted) {
                continue :sw S_ABORT_FETCH;
            }

            dmaSync(gb, &cycles);
            gb.object_low_line_address = getObjectLineAddress(gb, gb.objects_y[gb.n_visible_objs - 1], gb.mode2_y_bus, gb.mode2_x_bus);
            gb.object_tile_data[0] = vramRead(gb, gb.object_low_line_address);

            gb.cycles_for_line += 2;
            if (sleep(gb, 39, 2)) return;
            continue :sw 39;
        },
        39 => {
            if (gb.object_fetch_aborted) {
                continue :sw S_ABORT_FETCH;
            }

            gb.during_object_fetch = false;
            gb.cycles_for_line += 1;
            gb.object_low_line_address = getObjectLineAddress(gb, gb.objects_y[gb.n_visible_objs - 1], gb.mode2_y_bus, gb.mode2_x_bus);

            dmaSync(gb, &cycles);
            gb.object_tile_data[1] = vramRead(gb, gb.object_low_line_address + 1);
            if (sleep(gb, 40, 1)) return;
            continue :sw 40;
        },
        40 => {
            const object_flags = gb.mode2_x_bus;
            var palette: u8 = if ((object_flags & 0x10) != 0) 1 else 0;
            if (gb.cgb_mode) {
                palette = object_flags & 0x7;
            }
            fifoOverlayObjectRow(&gb.oam_fifo, gb.object_tile_data[0], gb.object_tile_data[1], palette, (object_flags & 0x80) != 0, if (gb.object_priority == gbm.OBJECT_PRIORITY_INDEX) gb.visible_objs[gb.n_visible_objs - 1] else 0, (object_flags & 0x20) != 0);

            gb.data_for_sel_glitch = if (gb.vram_ppu_blocked) 0xFF else gb.vram[gb.object_low_line_address + 1];
            gb.n_visible_objs -= 1;
            continue :sw S_OBJ_LOOP;
        },
        S_ABORT_FETCH => {
            gb.object_fetch_aborted = false;
            gb.during_object_fetch = false;

            renderPixelIfPossible(gb);
            advanceFetcherStateMachine(gb, &cycles);
            if (gb.position_in_line == 160) continue :sw S_SKIP_SLOW_MODE3;

            gb.cycles_for_line += 1;
            if (sleep(gb, 21, 1)) return;
            continue :sw 21;
        },
        21 => {
            if (gb.wx_166_interrupt_glitch) {
                gb.mode_for_interrupt = 0;
                statUpdate(gb);
            }
            continue :sw S_MODE3_LOOP;
        },
        S_SKIP_SLOW_MODE3 => {
            gb.position_in_line = neg(-16);
            gb.line_has_fractional_scrolling = false;

            if (gb.fetcher_state == FETCHER_GET_TILE_DATA_HIGH_T1 or
                gb.fetcher_state == FETCHER_GET_TILE_DATA_HIGH_T2)
            {
                // Make sure current_tile_data[1] holds the last tile data byte read
                gb.current_tile_data[1] = gb.current_tile_data[0];
            }
            if (gb.screen) |screen| {
                while (gb.lcd_x != 160 and !gb.disable_rendering) {
                    // Oh no! The PPU and LCD desynced! Fill the rest of the line with the last color.
                    const dest: usize = @as(usize, gb.lcd_x) + @as(usize, gb.current_line) * WIDTH;
                    screen[dest] = if (gb.lcd_x == 0) gb.background_palettes_rgb[0] else screen[dest - 1];
                    gb.lcd_x +%= 1;
                }
            }

            if (gb.current_line == 143) {
                gb.window_y = 0xFF;
            }
            if (!gb.isCgb() and gb.wy_triggered and (gb.io_registers[gbm.IO_LCDC] & gbm.LCDC_WIN_ENABLE) != 0 and gb.io_registers[gbm.IO_WX] == 166) {
                gb.wx_triggered = true;
                gb.window_tile_x = 1;
                gb.window_y +%= 1;
            } else {
                gb.wx_triggered = false;
            }

            if (!gb.cgb_double_speed) {
                gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
                gb.mode_for_interrupt = 0;
                gb.oam_read_blocked = gb.model >= gbm.MODEL_CGB_D;
                gb.vram_read_blocked = false;
                gb.oam_write_blocked = false;
                gb.vram_write_blocked = false;
            }

            gb.cycles_for_line += 1;
            if (sleep(gb, 22, 1)) return;
            continue :sw 22;
        },
        22 => {
            gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
            gb.mode_for_interrupt = 0;
            gb.oam_read_blocked = false;
            gb.vram_read_blocked = false;
            gb.oam_write_blocked = false;
            gb.vram_write_blocked = false;
            statUpdate(gb);

            gb.cycles_for_line += 2;
            if (sleep(gb, 33, 2)) return;
            continue :sw 33;
        },
        33 => {
            gb.cgb_palettes_blocked = !gb.cgb_double_speed;

            if (gb.hdma_on_hblank and !gb.halted and !gb.stopped) {
                gb.hdma_on = true;
            }

            gb.cycles_for_line += 2;
            if (sleep(gb, 36, 2)) return;
            continue :sw 36;
        },
        36 => {
            gb.cgb_palettes_blocked = false;

            if (gb.cycles_for_line > LINE_LENGTH - 2) {
                gb.cycles_for_line = 0;
                if (sleep(gb, 43, LINE_LENGTH - @as(u32, gb.cycles_for_line))) return;
                continue :sw 43;
            }

            const cycles_for_line: u16 = gb.cycles_for_line;
            gb.cycles_for_line = 0;
            if (sleep(gb, 11, LINE_LENGTH -% @as(u32, cycles_for_line) -% 2)) return;
            continue :sw 11;
        },
        43 => continue :sw 9,
        11 => {
            gb.cycles_for_line = 0;
            if (sleep(gb, 31, 2)) return;
            continue :sw 31;
        },
        31 => {
            if (gb.current_line != LINES - 1) {
                gb.mode_for_interrupt = 2;
            }

            // Todo: unverified timing
            gb.current_lcd_line +%= 1;
            continue :sw S_LINE_END;
        },
        S_LINE_END => {
            gb.current_line +%= 1;
            continue :sw S_LINE_LOOP;
        },
        // Lines 144 - 152
        S_VBLANK_LOOP => {
            if (gb.current_line < VIRTUAL_LINES - 1) {
                gb.ly_for_comparison = 0xFFFF;
                statUpdate(gb);
                if (sleep(gb, 26, 2)) return;
                continue :sw 26;
            }

            // Line 153
            gb.ly_for_comparison = 0xFFFF;
            statUpdate(gb);
            if (sleep(gb, 19, 2)) return;
            continue :sw 19;
        },
        26 => {
            gb.io_registers[gbm.IO_LY] = gb.current_line;
            if (gb.current_line == LINES and !gb.stat_interrupt_line and (gb.io_registers[gbm.IO_STAT] & 0x20) != 0) {
                gb.io_registers[gbm.IO_IF] |= 2;
            }
            if (sleep(gb, 12, 2)) return;
            continue :sw 12;
        },
        12 => {
            if (gb.delayed_glitch_hblank_interrupt) {
                gb.delayed_glitch_hblank_interrupt = false;
                gb.mode_for_interrupt = 0;
            }
            gb.ly_for_comparison = gb.current_line;
            statUpdate(gb);
            if (sleep(gb, 24, 1)) return;
            continue :sw 24;
        },
        24 => {
            if (gb.current_line == LINES) {
                // Entering VBlank state triggers the OAM interrupt
                gb.io_registers[gbm.IO_STAT] &= ~@as(u8, 3);
                gb.io_registers[gbm.IO_STAT] |= 1;
                gb.io_registers[gbm.IO_IF] |= 1;
                if (!gb.stat_interrupt_line and (gb.io_registers[gbm.IO_STAT] & 0x20) != 0) {
                    gb.io_registers[gbm.IO_IF] |= 2;
                }
                gb.mode_for_interrupt = 1;
                statUpdate(gb);

                if (gb.frame_skip_state == gbm.FRAMESKIP_LCD_TURNED_ON) {
                    if (gb.isCgb()) {
                        displayVblank(gb, gbm.VBLANK_NORMAL);
                        gb.frame_skip_state = gbm.FRAMESKIP_FIRST_FRAME_RENDERED;
                    } else {
                        updateFrameParity(gb);
                        displayVblank(gb, gbm.VBLANK_NORMAL);
                        gb.frame_skip_state = gbm.FRAMESKIP_FIRST_FRAME_RENDERED;
                    }
                } else {
                    updateFrameParity(gb);
                    displayVblank(gb, gbm.VBLANK_NORMAL);
                }
            }

            // 3640 is just a few cycles less than 4 lines
            gb.frame_repeat_countdown = LINES * LINE_LENGTH * 2 + (if (gb.model > gbm.MODEL_CGB_E) @as(u32, 5982) else 3640); // 8MHz units
            if (@as(u32, @bitCast(gb.display_cycles)) < gb.frame_repeat_countdown) {
                gb.frame_repeat_countdown -%= @bitCast(gb.display_cycles);
            } else {
                gb.frame_repeat_countdown = 0;
            }

            if (sleep(gb, 13, LINE_LENGTH - 5)) return;
            continue :sw 13;
        },
        13 => {
            gb.current_line +%= 1;
            continue :sw S_VBLANK_LOOP;
        },
        19 => {
            gb.io_registers[gbm.IO_LY] = 153;
            if (sleep(gb, 14, if (gb.model > gbm.MODEL_CGB_C) 2 else 4)) return;
            continue :sw 14;
        },
        14 => {
            if (gb.model <= gbm.MODEL_CGB_C and !gb.cgb_double_speed) {
                gb.io_registers[gbm.IO_LY] = 0;
            }
            gb.ly_for_comparison = 153;
            statUpdate(gb);
            if (sleep(gb, 15, if (gb.model > gbm.MODEL_CGB_C) 4 else 2)) return;
            continue :sw 15;
        },
        15 => {
            gb.io_registers[gbm.IO_LY] = 0;
            gb.ly_for_comparison = if (gb.model > gbm.MODEL_CGB_C or gb.cgb_double_speed) 153 else 0xFFFF;
            statUpdate(gb);
            if (sleep(gb, 16, 4)) return;
            continue :sw 16;
        },
        16 => {
            gb.ly_for_comparison = 0;
            statUpdate(gb);
            if (sleep(gb, 29, 12)) return;
            continue :sw 29;
        },
        29 => {
            if (sleep(gb, 17, LINE_LENGTH - 24)) return;
            continue :sw 17;
        },
        17 => {
            gb.current_line = 0;
            gb.wy_triggered = false;

            // TODO: not the correct timing
            gb.current_lcd_line = 0;
            continue :sw S_LINE_LOOP;
        },
        else => unreachable,
    }
}

/// GB_SLEEP for the display unit (divisor 2). Returns true when the state
/// machine must return (the state was saved).
inline fn sleep(gb: *GB, comptime state: i32, cycles: u32) bool {
    gb.display_cycles -%= @bitCast(cycles *% 2);
    if (gb.display_cycles <= 0) {
        gb.display_state = state;
        return true;
    }
    return false;
}
