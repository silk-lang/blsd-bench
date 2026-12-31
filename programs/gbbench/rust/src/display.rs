//! The PPU (display.c): modes, fetcher, FIFOs, objects, window, STAT/LY
//! timing, LCD on/off, DMG grey palette, CGB palettes with CORRECT_CURVES and
//! vblank callback types.

use crate::gb::*;

#[derive(Clone, Copy, Default)]
pub struct FifoItem {
    pub pixel: u8,
    pub palette: u8,
    pub priority: u8,
    pub bg_priority: bool,
}

const FIFO_LENGTH: u8 = 8;

#[derive(Clone, Copy, Default)]
pub struct Fifo {
    pub fifo: [FifoItem; 8],
    pub read_end: u8,
    pub size: u8,
}

impl Fifo {
    #[inline]
    fn clear(&mut self) {
        self.read_end = 0;
        self.size = 0;
    }

    #[inline]
    fn pop(&mut self) -> FifoItem {
        let ret = self.fifo[self.read_end as usize];
        self.read_end = (self.read_end + 1) & (FIFO_LENGTH - 1);
        self.size -= 1;
        ret
    }

    fn push_bg_row(&mut self, mut lower: u8, mut upper: u8, palette: u8, bg_priority: bool, flip_x: bool) {
        self.size = 8;
        if !flip_x {
            for i in 0..8 {
                self.fifo[i] = FifoItem { pixel: (lower >> 7) | ((upper >> 7) << 1), palette, priority: 0, bg_priority };
                lower <<= 1;
                upper <<= 1;
            }
        } else {
            for i in 0..8 {
                self.fifo[i] = FifoItem { pixel: (lower & 1) | ((upper & 1) << 1), palette, priority: 0, bg_priority };
                lower >>= 1;
                upper >>= 1;
            }
        }
    }

    fn overlay_object_row(&mut self, mut lower: u8, mut upper: u8, palette: u8, bg_priority: bool, priority: u8, flip_x: bool) {
        while self.size < FIFO_LENGTH {
            self.fifo[((self.read_end + self.size) & (FIFO_LENGTH - 1)) as usize] = FifoItem::default();
            self.size += 1;
        }

        let flip_xor: u8 = if flip_x { 0 } else { 0x7 };

        for i in (0..8u8).rev() {
            let pixel = (lower >> 7) | ((upper >> 7) << 1);
            let target = &mut self.fifo[((self.read_end + (i ^ flip_xor)) & (FIFO_LENGTH - 1)) as usize];
            if pixel != 0 && (target.pixel == 0 || target.priority > priority) {
                target.pixel = pixel;
                target.palette = palette;
                target.bg_priority = bg_priority;
                target.priority = priority;
            }
            lower <<= 1;
            upper <<= 1;
        }
    }
}

const MODE2_LENGTH: i32 = 80;
const LINE_LENGTH: i32 = 456;
const LINES: u8 = 144;
const WIDTH: usize = 160;
const VIRTUAL_LINES: u8 = (LCDC_PERIOD / LINE_LENGTH as u32) as u8; // = 154

const GREY_PALETTE: [(u8, u8, u8); 5] =
    [(0x00, 0x00, 0x00), (0x55, 0x55, 0x55), (0xAA, 0xAA, 0xAA), (0xFF, 0xFF, 0xFF), (0xFF, 0xFF, 0xFF)];

const CURVE: [u8; 32] = [
    0, 6, 12, 20, 28, 36, 45, 56, 66, 76, 88, 100, 113, 125, 137, 149, 161, 172, 182, 192, 202, 210, 218, 225, 232,
    238, 243, 247, 250, 252, 254, 255,
];

const FETCHER_GET_TILE_T1: u8 = 0;
const FETCHER_GET_TILE_T2: u8 = 1;
const FETCHER_GET_TILE_DATA_LOWER_T1: u8 = 2;
const FETCHER_GET_TILE_DATA_LOWER_T2: u8 = 3;
const FETCHER_GET_TILE_DATA_HIGH_T1: u8 = 4;
const FETCHER_GET_TILE_DATA_HIGH_T2: u8 = 5;
const FETCHER_PUSH: u8 = 6;

/* Resume points of GB_display_run that are not SameBoy states (loop heads and
   goto targets); SameBoy's own states keep their GB_STATE numbers because
   memory.c compares display_state against them. */
const DS_ENTRY: i32 = 0;
const DS_LCD_OFF_LOOP: i32 = 100;
const DS_LINE_LOOP: i32 = 101;
const DS_OAM_LOOP: i32 = 102;
const DS_OAM_DONE: i32 = 103;
const DS_MODE3_START: i32 = 104;
const DS_MODE3_LOOP: i32 = 105;
const DS_OBJ_LOOP: i32 = 106;
const DS_OBJ_FETCH_WAIT: i32 = 107;
const DS_ABORT_OBJ: i32 = 108;
const DS_SKIP_SLOW_MODE3: i32 = 109;
const DS_VBLANK_LOOP: i32 = 110;
const DS_LINE153: i32 = 111;
/// The `display9` label (mode 3 abort); SameBoy never sleeps in state 9.
const DS_DISPLAY9: i32 = 112;
const DS_WINDOW_ACTIVATE_END: i32 = 113;
const DS_AFTER_WINDOW: i32 = 114;

#[inline]
fn flip(mut x: u8) -> u8 {
    x = (x & 0xF0) >> 4 | (x & 0x0F) << 4;
    x = (x & 0xCC) >> 2 | (x & 0x33) << 2;
    x = (x & 0xAA) >> 1 | (x & 0x55) << 1;
    x
}

#[inline]
fn rgb_encode(r: u8, g: u8, b: u8) -> u32 {
    ((r as u32) << 16) | ((g as u32) << 8) | b as u32
}

#[derive(Clone, Copy, Default)]
struct ObjPixel {
    pixel: u8,
    priority: u8,
    palette: u8,
    bg_priority: bool,
}

impl Gb {
    /// GB_update_dmg_palette
    pub fn update_dmg_palette(&mut self) {
        if self.rgb_encode_set && !self.is_cgb {
            let p = &GREY_PALETTE;
            let c3 = rgb_encode(p[3].0, p[3].1, p[3].2);
            self.object_palettes_rgb[4] = c3;
            self.object_palettes_rgb[0] = c3;
            self.background_palettes_rgb[0] = c3;
            let c2 = rgb_encode(p[2].0, p[2].1, p[2].2);
            self.object_palettes_rgb[5] = c2;
            self.object_palettes_rgb[1] = c2;
            self.background_palettes_rgb[1] = c2;
            let c1 = rgb_encode(p[1].0, p[1].1, p[1].2);
            self.object_palettes_rgb[6] = c1;
            self.object_palettes_rgb[2] = c1;
            self.background_palettes_rgb[2] = c1;
            let c0 = rgb_encode(p[0].0, p[0].1, p[0].2);
            self.object_palettes_rgb[7] = c0;
            self.object_palettes_rgb[3] = c0;
            self.background_palettes_rgb[3] = c0;
            // LCD off color
            self.background_palettes_rgb[4] = rgb_encode(p[4].0, p[4].1, p[4].2);
        }
    }

    /// GB_set_rgb_encode_callback
    pub fn set_rgb_encode_callback(&mut self) {
        self.rgb_encode_set = true;
        self.update_dmg_palette();
        for i in 0..32u8 {
            self.palette_changed(true, i * 2);
            self.palette_changed(false, i * 2);
        }
    }

    /// GB_set_color_correction_mode(GB_COLOR_CORRECTION_CORRECT_CURVES)
    pub fn set_color_correction_mode_curves(&mut self) {
        if self.is_cgb {
            for i in 0..32u8 {
                self.palette_changed(false, i * 2);
                self.palette_changed(true, i * 2);
            }
        }
    }

    /// GB_convert_rgb15 with CORRECT_CURVES, no light temperature
    pub fn convert_rgb15(&self, color: u16) -> u32 {
        let r = (color & 0x1F) as usize;
        let g = ((color >> 5) & 0x1F) as usize;
        let b = ((color >> 10) & 0x1F) as usize;
        rgb_encode(CURVE[r], CURVE[g], CURVE[b])
    }

    /// GB_palette_changed
    pub fn palette_changed(&mut self, background_palette: bool, index: u8) {
        if !self.rgb_encode_set || !self.is_cgb {
            return;
        }
        let base = if background_palette { BG_PALETTES } else { OBJ_PALETTES };
        let color = self.s.oam[base + (index & !1) as usize] as u16 | ((self.s.oam[base + (index | 1) as usize] as u16) << 8);
        let rgb = self.convert_rgb15(color);
        if background_palette {
            self.background_palettes_rgb[(index / 2) as usize] = rgb;
        } else {
            self.object_palettes_rgb[(index / 2) as usize] = rgb;
        }
    }

    /// GB_display_vblank
    pub fn display_vblank(&mut self, typ: u8) {
        self.vblank_just_occured = true;
        self.s.cycles_since_vblank_callback = 0;
        self.s.lcd_disabled_outside_of_vblank = false;

        /* turbo: GB_timing_sync_turbo always returns false (GB_DISABLE_TIMEKEEPING) */

        if self.is_cgb
            && typ == VBLANK_NORMAL
            && self.s.frame_repeat_countdown > 0
            && self.s.frame_skip_state == FRAMESKIP_LCD_TURNED_ON
        {
            self.on_vblank(VBLANK_REPEAT);
            self.timing_sync();
            return;
        }

        let is_ppu_stopped = !self.is_cgb && self.s.stopped && (self.s.io[IO_LCDC] & LCDC_ENABLE) != 0;

        if ((self.s.io[IO_LCDC] & LCDC_ENABLE) == 0 || is_ppu_stopped) || self.s.frame_skip_state == FRAMESKIP_LCD_TURNED_ON {
            /* LCD is off, set screen to white or black (if LCD is on in stop mode) */
            let color = if self.is_cgb {
                self.convert_rgb15(0x7FFF)
            } else if is_ppu_stopped {
                self.background_palettes_rgb[0]
            } else {
                self.background_palettes_rgb[4]
            };
            for px in self.screen[..WIDTH * LINES as usize].iter_mut() {
                *px = color;
            }
        }

        self.on_vblank(typ);
        self.timing_sync();
    }

    fn wy_check(&mut self) {
        if self.s.io[IO_LCDC] & LCDC_ENABLE == 0 {
            return;
        }

        let mut comparison = self.s.current_line;
        if (!self.is_cgb || self.s.cgb_double_speed) && self.s.ly_for_comparison != 0xFF {
            comparison = self.s.ly_for_comparison as u8;
        }

        if (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) != 0 && self.s.io[IO_WY] == comparison {
            self.s.wy_triggered = true;
        }
    }

    /// GB_STAT_update
    pub fn stat_update(&mut self) {
        if self.s.io[IO_LCDC] & LCDC_ENABLE == 0 {
            return;
        }
        if self.is_dma_active() && (self.s.io[IO_STAT] & 3) == 2 {
            self.s.io[IO_STAT] &= !3;
        }

        let previous_interrupt_line = self.s.stat_interrupt_line;
        /* Set LY=LYC bit */
        /* model <= CGB_C applies to DMG-B only among the supported models */
        if self.s.ly_for_comparison != 0xFFFF || (self.s.model <= MODEL_CGB_C && !self.s.cgb_double_speed) {
            if self.s.ly_for_comparison == self.s.io[IO_LYC] as u16 {
                self.s.lyc_interrupt_line = true;
                self.s.io[IO_STAT] |= 4;
            } else {
                if self.s.ly_for_comparison != 0xFFFF {
                    self.s.lyc_interrupt_line = false;
                }
                self.s.io[IO_STAT] &= !4;
            }
        }

        self.s.stat_interrupt_line = match self.s.mode_for_interrupt {
            0 => self.s.io[IO_STAT] & 8 != 0,
            1 => self.s.io[IO_STAT] & 0x10 != 0,
            2 => self.s.io[IO_STAT] & 0x20 != 0,
            _ => false,
        };

        /* User requested a LY=LYC interrupt and the LY=LYC bit is on */
        if (self.s.io[IO_STAT] & 0x40) != 0 && self.s.lyc_interrupt_line {
            self.s.stat_interrupt_line = true;
        }

        if self.s.stat_interrupt_line && !previous_interrupt_line {
            self.s.io[IO_IF] |= 2;
        }
    }

    /// GB_lcd_off
    pub fn lcd_off(&mut self) {
        self.s.cycles_for_line = 0;
        self.s.display_state = 0;
        self.s.display_cycles = 0;
        /* When the LCD is disabled, state is constant */

        if self.s.hdma_on_hblank && (self.s.io[IO_STAT] & 3) != 0 {
            self.s.hdma_on = true;
        }

        /* When the LCD is off, LY is 0 and STAT mode is 0.  */
        self.s.io[IO_LY] = 0;
        self.s.io[IO_STAT] &= !3;

        self.s.oam_read_blocked = false;
        self.s.vram_read_blocked = false;
        self.s.oam_write_blocked = false;
        self.s.vram_write_blocked = false;
        self.s.cgb_palettes_blocked = false;

        self.s.current_line = 0;
        self.s.ly_for_comparison = 0;

        self.s.accessed_oam_row = 0xFF;
        self.s.wy_triggered = false;
    }

    #[inline]
    fn ppu_oam_read(&self, addr: u8) -> u8 {
        if self.s.oam_ppu_blocked {
            return 0xFF;
        }
        if self.s.dma_current_dest <= 0xA0 && self.s.dma_current_dest > 0 {
            if self.hdma_in_progress {
                return self.read_oam(((self.s.hdma_current_src & !1) | (addr as u16 & 1)) as u8);
            }
            if self.s.dma_current_dest != 0xA0 {
                return self.s.oam[((self.s.dma_current_dest & !1) | (addr & 1)) as usize];
            }
        }
        self.s.oam[addr as usize]
    }

    fn add_object_from_index(&mut self, index: u8) {
        if !self.is_dma_active() || self.s.halted || self.s.stopped {
            self.s.mode2_y_bus = self.ppu_oam_read(index.wrapping_mul(4));
            self.s.mode2_x_bus = self.ppu_oam_read(index.wrapping_mul(4).wrapping_add(1));
        }

        if self.s.n_visible_objs == 10 {
            return;
        }

        if self.is_dma_active() && (self.s.halted || self.s.stopped) {
            if self.s.model < MODEL_CGB_E {
                return;
            }
        }

        if self.s.oam_ppu_blocked {
            return;
        }

        let height_16 = (self.s.io[IO_LCDC] & LCDC_OBJ_SIZE) != 0;
        let y: i32 = self.s.mode2_y_bus as i32 - 16;
        let line = self.s.current_line as i32;
        /* This reverse sorts the visible objects by location and priority */
        if y <= line && y + (if height_16 { 16 } else { 8 }) > line {
            let n = self.s.n_visible_objs as usize;
            let mut j = 0usize;
            while j < n {
                if self.s.objects_x[j] <= self.s.mode2_x_bus {
                    break;
                }
                j += 1;
            }
            self.s.visible_objs.copy_within(j..n, j + 1);
            self.s.objects_x.copy_within(j..n, j + 1);
            self.s.objects_y.copy_within(j..n, j + 1);
            self.s.visible_objs[j] = index;
            self.s.objects_x[j] = self.s.mode2_x_bus;
            self.s.objects_y[j] = self.s.mode2_y_bus;
            self.s.n_visible_objs += 1;
        }
    }

    #[inline]
    fn screen_index(&self) -> usize {
        self.s.lcd_x as usize + self.s.current_line as usize * WIDTH
    }

    fn render_pixel_if_possible(&mut self) {
        let mut draw_oam = false;
        let mut bg_enabled = true;

        // Rendering (including scrolling adjustment) does not occur as long as an object at x=0 is pending
        if self.s.n_visible_objs != 0
            && ((self.s.io[IO_LCDC] & LCDC_OBJ_EN) != 0 || self.is_cgb)
            && self.s.objects_x[self.s.n_visible_objs as usize - 1] == 0
        {
            return;
        }

        if self.s.bg_fifo.size == 0 {
            return;
        }

        let fifo_item = if self.s.insert_bg_pixel {
            self.s.insert_bg_pixel = false;
            FifoItem::default()
        } else {
            self.s.bg_fifo.pop()
        };
        let mut bg_priority = fifo_item.bg_priority;

        let mut oam_fifo_item = FifoItem::default();
        if self.s.oam_fifo.size != 0 {
            oam_fifo_item = self.s.oam_fifo.pop();
            if oam_fifo_item.pixel != 0 && (self.s.io[IO_LCDC] & LCDC_OBJ_EN) != 0 {
                draw_oam = true;
                bg_priority |= oam_fifo_item.bg_priority;
            }
        }

        // (gb->position_in_line + 16 < 8) is (gb->position_in_line < -8) in unsigned logic
        if self.s.position_in_line.wrapping_add(16) < 8 {
            if self.s.position_in_line == (-17i8) as u8 {
                self.s.position_in_line = (-16i8) as u8;
            } else if (self.s.position_in_line & 7) == (self.s.io[IO_SCX] & 7) {
                self.s.position_in_line = (-8i8) as u8;
            } else if self.s.window_is_being_fetched
                && (self.s.position_in_line & 7) == 6
                && (self.s.io[IO_SCX] & 7) == 7
            {
                self.s.position_in_line = (-8i8) as u8;
            } else if self.s.position_in_line == (-9i8) as u8 {
                self.s.position_in_line = (-16i8) as u8;
                return;
            } else {
                self.s.line_has_fractional_scrolling = true;
            }
        }

        self.s.window_is_being_fetched = false;

        /* Drop pixels for scrollings */
        if self.s.position_in_line >= 160 {
            self.s.position_in_line = self.s.position_in_line.wrapping_add(1);
            return;
        }

        /* Mixing */

        if (self.s.io[IO_LCDC] & LCDC_BG_EN) == 0 {
            if self.s.cgb_mode {
                bg_priority = false;
            } else {
                bg_enabled = false;
            }
        }

        let dest = self.screen_index();

        {
            let mut pixel = if bg_enabled { fifo_item.pixel } else { 0 };
            if pixel != 0 && bg_priority {
                draw_oam = false;
            }
            if !self.s.cgb_mode {
                pixel = (self.s.io[IO_BGP] >> (pixel << 1)) & 3;
            }
            if self.s.cgb_palettes_ppu_blocked {
                self.screen[dest] = rgb_encode(0, 0, 0);
            } else {
                self.screen[dest] = self.background_palettes_rgb[(fifo_item.palette * 4 + pixel) as usize];
            }
        }

        if draw_oam {
            let mut pixel = oam_fifo_item.pixel;
            if !self.s.cgb_mode {
                /* Todo: Verify access timings */
                let reg = if oam_fifo_item.palette != 0 { IO_OBP1 } else { IO_OBP0 };
                pixel = (self.s.io[reg] >> (pixel << 1)) & 3;
            }
            if self.s.cgb_palettes_ppu_blocked {
                self.screen[dest] = rgb_encode(0, 0, 0);
            } else {
                self.screen[dest] = self.object_palettes_rgb[(oam_fifo_item.palette * 4 + pixel) as usize];
            }
        }

        self.s.position_in_line = self.s.position_in_line.wrapping_add(1);
        self.s.lcd_x = self.s.lcd_x.wrapping_add(1);
    }

    #[inline]
    fn dma_sync(&mut self, cycles: &mut u32) {
        if self.is_dma_active() {
            let mut offset = cycles.wrapping_sub(self.s.display_cycles as u32); // Time passed in 8MHz ticks
            if offset != 0 {
                *cycles = self.s.display_cycles as u32;
                if !self.s.cgb_double_speed {
                    offset >>= 1; // Convert to T-cycles
                }
                let old = self.s.dma_cycles as u32;
                self.s.dma_cycles = offset as u16;
                self.dma_run();
                self.s.dma_cycles = old.wrapping_sub(offset) as u16;
            }
        }
    }

    #[inline]
    fn fetcher_y(&self) -> u8 {
        if self.s.wx_triggered {
            self.s.window_y
        } else {
            self.s.current_line.wrapping_add(self.s.io[IO_SCY])
        }
    }

    fn ppu_vram_read(&mut self, mut addr: u16) -> u8 {
        if self.s.vram_ppu_blocked {
            return 0xFF;
        }
        if self.hdma_in_progress {
            self.addr_for_hdma_conflict = addr;
            return 0;
        }
        // TODO: what if both?
        else if self.s.dma_current_dest <= 0xA0
            && self.s.dma_current_dest > 0
            && (self.s.dma_current_src & 0xE000) == 0x8000
        {
            // DMAing from VRAM!
            let offset: u16 = 1 - (self.s.halted || self.s.stopped) as u16;
            if self.is_cgb {
                if self.s.dma_ppu_vram_conflict {
                    addr = (self.s.dma_ppu_vram_conflict_addr & 0x1FFF) | (addr & 0x2000);
                } else if self.s.dma_cycles_modulo != 0 && !self.s.halted && !self.s.stopped {
                    addr &= 0x2000;
                    addr |= self.s.dma_current_src.wrapping_sub(offset) & 0x1FFF;
                } else {
                    addr &= 0x2000 | (self.s.dma_current_src.wrapping_sub(offset) & 0x1FFF);
                    self.s.dma_ppu_vram_conflict_addr = addr;
                    self.s.dma_ppu_vram_conflict = !self.s.halted && !self.s.stopped;
                }
            } else {
                addr |= self.s.dma_current_src.wrapping_sub(offset) & 0x1FFF;
            }
            let v = self.vram[((addr & 0x1FFF) as usize) | if self.s.cgb_vram_bank { 0x2000 } else { 0 }];
            self.s.oam[self.s.dma_current_dest as usize - offset as usize] = v;
        }
        self.vram[addr as usize]
    }

    fn data_for_tile_sel_glitch(&mut self, should_use: &mut bool, cgb_d_glitch: &mut bool) -> u8 {
        *should_use = true;
        *cgb_d_glitch = false;

        if self.s.last_tileset {
            /* model != CGB_D */
            *should_use = (self.s.current_tile & 0x80) == 0;
            return self.s.current_tile;
        }
        self.s.data_for_sel_glitch
    }

    /// GB_update_wx_glitch
    pub fn update_wx_glitch(&mut self) {
        if !self.is_cgb {
            return;
        }
        if (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) == 0 || !self.s.wy_triggered {
            self.s.cgb_wx_glitch = false;
            return;
        }
        if self.s.io[IO_WX] == 0 {
            self.s.cgb_wx_glitch = self.s.position_in_line.wrapping_add(16) <= 8
                || (self.s.position_in_line == (-7i8) as u8 && self.s.line_has_fractional_scrolling);
            return;
        }
        self.s.cgb_wx_glitch = self
            .s
            .position_in_line
            .wrapping_add(7)
            .wrapping_add(self.s.window_is_being_fetched as u8)
            == self.s.io[IO_WX];
    }

    fn tile_data_base(&self) -> u16 {
        let mut tile_address: u16 = if self.s.last_tileset {
            (self.s.current_tile as u16).wrapping_mul(0x10)
        } else {
            ((self.s.current_tile as i8 as i32) * 0x10 + 0x1000) as u16
        };
        if self.s.current_tile_attributes & 8 != 0 {
            tile_address = tile_address.wrapping_add(0x2000);
        }
        tile_address
    }

    fn advance_fetcher_state_machine(&mut self, cycles: &mut u32) {
        match self.s.fetcher_state {
            FETCHER_GET_TILE_T1 => {
                self.update_wx_glitch();
                let mut map: u16 = 0x1800;

                if (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) == 0 {
                    self.s.wx_triggered = false;
                }

                if (self.s.io[IO_LCDC] & LCDC_BG_MAP) != 0 && !self.s.wx_triggered {
                    map = 0x1C00;
                } else if (self.s.io[IO_LCDC] & LCDC_WIN_MAP) != 0 && self.s.wx_triggered {
                    map = 0x1C00;
                }

                let y = self.fetcher_y();
                let x: u8 = if self.s.wx_triggered {
                    self.s.window_tile_x
                } else if self.s.position_in_line.wrapping_add(16) < 8 {
                    self.s.io[IO_SCX] >> 3
                } else {
                    let v = self.s.io[IO_SCX] as i32 + self.s.position_in_line as i32 + 8
                        - (self.is_cgb && !self.s.during_object_fetch) as i32;
                    ((v / 8) & 0x1F) as u8
                };
                /* model > CGB_C: the value is cached on CGB-D and newer */
                if self.s.model > MODEL_CGB_C {
                    self.s.fetcher_y = y;
                }
                self.s.last_tile_index_address = map + x as u16 + (y / 8) as u16 * 32;
                self.s.fetcher_state += 1;
            }
            FETCHER_GET_TILE_T2 => {
                if self.s.cgb_wx_glitch {
                    self.s.fetcher_state += 1;
                    return;
                }
                self.dma_sync(cycles);
                self.s.current_tile = self.ppu_vram_read(self.s.last_tile_index_address);
                if self.is_cgb {
                    /* The CGB actually accesses both the tile index AND the attributes in the same T-cycle. */
                    self.s.current_tile_attributes = self.ppu_vram_read(self.s.last_tile_index_address + 0x2000);
                }
                self.s.fetcher_state += 1;
            }
            FETCHER_GET_TILE_DATA_LOWER_T1 => {
                self.update_wx_glitch();

                let mut y_flip: u8 = 0;
                let y = if self.s.model > MODEL_CGB_C { self.s.fetcher_y } else { self.fetcher_y() };

                self.s.last_tileset = (self.s.io[IO_LCDC] & LCDC_TILE_SEL) != 0;
                let tile_address = self.tile_data_base();
                if self.s.current_tile_attributes & 0x40 != 0 {
                    y_flip = 0x7;
                }
                self.s.last_tile_data_address = tile_address.wrapping_add((((y & 7) ^ y_flip) as u16) * 2);
                self.s.fetcher_state += 1;
            }
            FETCHER_GET_TILE_DATA_LOWER_T2 => {
                if self.s.cgb_wx_glitch {
                    self.s.current_tile_data[0] = self.s.current_tile_data[1];
                    self.s.fetcher_state += 1;
                    return;
                }
                self.dma_sync(cycles);
                let mut use_glitched = false;
                let mut cgb_d_glitch = false;
                if self.tile_sel_glitch {
                    self.s.current_tile_data[0] = self.data_for_tile_sel_glitch(&mut use_glitched, &mut cgb_d_glitch);
                }
                if !use_glitched {
                    self.s.current_tile_data[0] = self.ppu_vram_read(self.s.last_tile_data_address);
                }
                if self.s.last_tileset && self.tile_sel_glitch {
                    self.s.data_for_sel_glitch = self.ppu_vram_read(self.s.last_tile_data_address);
                } else if cgb_d_glitch {
                    self.s.data_for_sel_glitch = self.ppu_vram_read(self.s.last_tile_data_address & !0x1000);
                }
                self.s.fetcher_state += 1;
            }
            FETCHER_GET_TILE_DATA_HIGH_T1 => {
                self.update_wx_glitch();

                let y = if self.s.model > MODEL_CGB_C { self.s.fetcher_y } else { self.fetcher_y() };

                self.s.last_tileset = (self.s.io[IO_LCDC] & LCDC_TILE_SEL) != 0;
                let tile_address = self.tile_data_base();
                let mut y_flip: u8 = 0;
                if self.s.current_tile_attributes & 0x40 != 0 {
                    y_flip = 0x7;
                }
                self.s.last_tile_data_address = tile_address.wrapping_add((((y & 7) ^ y_flip) as u16) * 2 + 1);
                self.s.fetcher_state += 1;
            }
            FETCHER_GET_TILE_DATA_HIGH_T2 => {
                if self.s.cgb_wx_glitch {
                    self.s.current_tile_data[1] = self.s.current_tile_data[0];
                    self.s.fetcher_state += 1;
                    if self.s.wx_triggered {
                        self.s.window_tile_x = self.s.window_tile_x.wrapping_add(1);
                        self.s.window_tile_x &= 0x1F;
                    }
                    return;
                }
                self.dma_sync(cycles);
                let mut use_glitched = false;
                let mut cgb_d_glitch = false;
                if self.tile_sel_glitch {
                    self.s.current_tile_data[1] = self.data_for_tile_sel_glitch(&mut use_glitched, &mut cgb_d_glitch);
                    if cgb_d_glitch {
                        self.s.last_tile_data_address = self.s.last_tile_data_address.wrapping_sub(1);
                    }
                }
                if !use_glitched {
                    let v = self.ppu_vram_read(self.s.last_tile_data_address);
                    self.s.current_tile_data[1] = v;
                    self.s.data_for_sel_glitch = v;
                }
                if self.s.last_tileset && self.tile_sel_glitch {
                    self.s.data_for_sel_glitch = self.ppu_vram_read(self.s.last_tile_data_address);
                }
                /* cgb_d_glitch is never set on the supported models */
                if self.s.wx_triggered {
                    self.s.window_tile_x = self.s.window_tile_x.wrapping_add(1);
                    self.s.window_tile_x &= 0x1F;
                }
                // fallthrough
                self.fetcher_push();
            }
            _ => self.fetcher_push(),
        }
    }

    fn fetcher_push(&mut self) {
        self.s.fetcher_state = FETCHER_PUSH;
        if self.s.bg_fifo.size > 0 {
            return;
        }

        if self.s.wy_triggered
            && (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) == 0
            && !self.is_cgb
            && !self.s.disable_window_pixel_insertion_glitch
        {
            /* See https://github.com/LIJI32/SameBoy/issues/278 for documentation */
            let mut logical_position = self.s.position_in_line.wrapping_add(7);
            if logical_position > 167 {
                logical_position = 0;
            }
            if self.s.io[IO_WX] == logical_position {
                self.s.bg_fifo.read_end = self.s.bg_fifo.read_end.wrapping_sub(1);
                self.s.bg_fifo.read_end &= FIFO_LENGTH - 1;
                self.s.bg_fifo.fifo[self.s.bg_fifo.read_end as usize] = FifoItem::default();
                self.s.bg_fifo.size = 1;
                return;
            }
        }

        let attrs = self.s.current_tile_attributes;
        self.s.bg_fifo.push_bg_row(
            self.s.current_tile_data[0],
            self.s.current_tile_data[1],
            attrs & 7,
            attrs & 0x80 != 0,
            attrs & 0x20 != 0,
        );
        self.s.fetcher_state = FETCHER_GET_TILE_T1;
    }

    fn get_object_line_address(&self, y: u8, tile: u8, flags: u8) -> u16 {
        let height_16 = (self.s.io[IO_LCDC] & LCDC_OBJ_SIZE) != 0;
        let mut tile_y = self.s.current_line.wrapping_sub(y) & if height_16 { 0xF } else { 7 };

        if flags & 0x40 != 0 {
            /* Flip Y */
            tile_y ^= if height_16 { 0xF } else { 7 };
        }

        let mut line_address: u16 = (if height_16 { tile & 0xFE } else { tile }) as u16 * 0x10 + tile_y as u16 * 2;

        if self.s.cgb_mode && (flags & 0x8) != 0 {
            /* Use VRAM bank 2 */
            line_address += 0x2000;
        }
        line_address
    }

    #[inline]
    fn get_tile_data(&self, tile_x: u8, y: u8, map: u16) -> (u8, u8, u8) {
        let index = map as usize + (tile_x & 0x1F) as usize + (y / 8) as usize * 32;
        let current_tile = self.vram[index];
        let attributes = if self.is_cgb { self.vram[0x2000 + index] } else { 0 };

        let mut tile_address: u16 = if self.s.io[IO_LCDC] & LCDC_TILE_SEL != 0 {
            current_tile as u16 * 0x10
        } else {
            ((current_tile as i8 as i32) * 0x10 + 0x1000) as u16
        };
        if attributes & 8 != 0 {
            tile_address += 0x2000;
        }
        let mut y_flip: u8 = 0;
        if attributes & 0x40 != 0 {
            y_flip = 0x7;
        }

        let row = tile_address as usize + (((y & 7) ^ y_flip) as usize) * 2;
        let mut data0 = self.vram[row];
        let mut data1 = self.vram[row + 1];

        if attributes & 0x20 != 0 {
            data0 = flip(data0);
            data1 = flip(data1);
        }
        (attributes, data0, data1)
    }

    fn render_line(&mut self) {
        if self.s.current_line > 144 {
            return; // Corrupt save state
        }

        let mut object_buffer = [ObjPixel::default(); 160 + 16];

        if self.s.n_visible_objs != 0 && (self.s.io[IO_LCDC] & LCDC_OBJ_EN) != 0 {
            while self.s.n_visible_objs != 0 {
                let object_index = self.s.visible_objs[self.s.n_visible_objs as usize - 1] as usize;
                let priority: u8 = if self.s.object_priority == OBJECT_PRIORITY_X { 0 } else { object_index as u8 };
                let obj_y = self.s.oam[object_index * 4];
                let obj_x = self.s.oam[object_index * 4 + 1];
                let obj_tile = self.s.oam[object_index * 4 + 2];
                let obj_flags = self.s.oam[object_index * 4 + 3];
                self.s.n_visible_objs -= 1;

                let line_address = self.get_object_line_address(obj_y, obj_tile, obj_flags) as usize;
                let mut data0 = self.vram[line_address];
                let mut data1 = self.vram[line_address + 1];
                if self.s.n_visible_objs == 0 {
                    self.s.data_for_sel_glitch = data1;
                }
                if obj_flags & 0x20 != 0 {
                    data0 = flip(data0);
                    data1 = flip(data1);
                }

                if obj_x >= 168 {
                    continue;
                }
                let mut p = obj_x as usize;
                for _ in 0..8 {
                    let pixel = (data0 >> 7) | ((data1 >> 7) << 1);
                    data0 <<= 1;
                    data1 <<= 1;
                    let o = &mut object_buffer[p];
                    if pixel != 0 && (o.pixel == 0 || priority < o.priority) {
                        o.pixel = pixel;
                        o.priority = priority;

                        if self.s.cgb_mode {
                            o.palette = obj_flags & 0x7;
                        } else {
                            o.palette = (obj_flags & 0x10) >> 4;
                        }
                        o.bg_priority = obj_flags & 0x80 != 0;
                    }
                    p += 1;
                }
            }
        }

        let mut p = WIDTH * self.s.current_line as usize;
        let mut obj_ptr = 8usize;

        if !self.s.cgb_mode && (self.s.io[IO_LCDC] & LCDC_BG_EN) == 0 {
            let bg = self.background_palettes_rgb[(self.s.io[IO_BGP] & 3) as usize];
            for _ in 0..160 {
                let o = object_buffer[obj_ptr];
                if o.pixel != 0 {
                    let mut pixel = o.pixel;
                    if !self.s.cgb_mode {
                        pixel = (self.s.io[IO_OBP0 + o.palette as usize] >> (pixel << 1)) & 3;
                    }
                    self.screen[p] = self.object_palettes_rgb[(pixel + (o.palette & 7) * 4) as usize];
                } else {
                    self.screen[p] = bg;
                }
                p += 1;
                obj_ptr += 1;
            }
            return;
        }

        let mut pixels: u32 = 0;
        let mut tile_x: u8 = self.s.io[IO_SCX] / 8;
        let fractional_scroll = (self.s.io[IO_SCX] & 7) as u32;
        let mut map: u16 = 0x1800;
        if self.s.io[IO_LCDC] & LCDC_BG_MAP != 0 {
            map = 0x1C00;
        }
        let mut y: u8 = self.s.current_line.wrapping_add(self.s.io[IO_SCY]);
        let (mut attributes, mut data0, mut data1) = self.get_tile_data(tile_x, y, map);

        macro_rules! do_pixel {
            () => {{
                let mut pixel = (data0 >> 7) | ((data1 >> 7) << 1);
                data0 <<= 1;
                data1 <<= 1;
                let o = object_buffer[obj_ptr];
                if o.pixel != 0
                    && (pixel == 0
                        || !(o.bg_priority || (attributes & 0x80) != 0)
                        || (self.s.io[IO_LCDC] & LCDC_BG_EN) == 0)
                {
                    pixel = o.pixel;
                    if !self.s.cgb_mode {
                        pixel = (self.s.io[IO_OBP0 + o.palette as usize] >> (pixel << 1)) & 3;
                    }
                    self.screen[p] = self.object_palettes_rgb[(pixel + (o.palette & 7) * 4) as usize];
                } else {
                    if !self.s.cgb_mode {
                        pixel = (self.s.io[IO_BGP] >> (pixel << 1)) & 3;
                    }
                    self.screen[p] = self.background_palettes_rgb[(pixel + (attributes & 7) * 4) as usize];
                }
                p += 1;
                pixels += 1;
                obj_ptr += 1;
            }};
        }

        // First 1-8 pixels
        data0 <<= fractional_scroll;
        data1 <<= fractional_scroll;
        let mut check_window = self.s.wy_triggered && (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) != 0;

        /* The C code jumps into the first loop's "activate_window" block from
           the later loops; `activate` models that goto. */
        let mut activate = false;
        let mut i = fractional_scroll;
        while i < 8 {
            if check_window && self.s.io[IO_WX] as u32 == pixels + 7 {
                activate = true;
                break;
            }
            do_pixel!();
            i += 1;
        }
        loop {
            if activate {
                activate = false;
                check_window = false;
                map = if self.s.io[IO_LCDC] & LCDC_WIN_MAP != 0 { 0x1C00 } else { 0x1800 };
                tile_x = 0xFF;
                self.s.window_y = self.s.window_y.wrapping_add(1);
                y = self.s.window_y;
            }
            tile_x = tile_x.wrapping_add(1);

            'middle: while pixels < 160 - 8 {
                let t = self.get_tile_data(tile_x, y, map);
                attributes = t.0;
                data0 = t.1;
                data1 = t.2;
                for _ in 0..8 {
                    if check_window && self.s.io[IO_WX] as u32 == pixels + 7 {
                        activate = true;
                        break 'middle;
                    }
                    do_pixel!();
                }
                tile_x = tile_x.wrapping_add(1);
            }
            if activate {
                continue;
            }

            self.s.fetcher_state = ((160 - pixels) & 7) as u8;
            let t = self.get_tile_data(tile_x, y, map);
            attributes = t.0;
            data0 = t.1;
            data1 = t.2;
            while pixels < 160 {
                if check_window && self.s.io[IO_WX] as u32 == pixels + 7 {
                    activate = true;
                    break;
                }
                do_pixel!();
            }
            if activate {
                continue;
            }
            break;
        }
        tile_x = tile_x.wrapping_add(1);

        let t = self.get_tile_data(tile_x, y, map);
        self.s.current_tile_data[0] = t.1;
        self.s.current_tile_data[1] = t.2;
        let _ = attributes;
    }

    fn mode3_batching_length(&self) -> u16 {
        if self.s.position_in_line != (-16i8) as u8 {
            return 0;
        }
        if self.s.hdma_on {
            return 0;
        }
        if self.s.stopped {
            return 0;
        }
        if self.is_dma_active() {
            return 0;
        }
        if self.s.wx_triggered {
            return 0;
        }
        if self.s.wy_triggered {
            if self.s.io[IO_LCDC] & LCDC_WIN_ENABLE != 0 {
                if self.s.io[IO_WX] < 7 || self.s.io[IO_WX] == 166 || self.s.io[IO_WX] == 167 {
                    return 0;
                }
            } else if self.s.io[IO_WX] < 167 && !self.is_cgb {
                return 0;
            }
        }

        // No objects or window, timing is trivial
        if self.s.n_visible_objs == 0 && !(self.s.wy_triggered && (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) != 0) {
            return 167 + (self.s.io[IO_SCX] & 7) as u16;
        }

        if self.s.hdma_on_hblank {
            return 0;
        }

        // No HBlank interrupt
        if self.s.io[IO_STAT] & 0x8 == 0 {
            return 300;
        }
        // No STAT interrupt requested
        if self.s.interrupt_enable & 2 == 0 {
            return 300;
        }

        0
    }

    #[inline]
    fn x_for_object_match(&self) -> u8 {
        let ret = self.s.position_in_line.wrapping_add(8);
        if ret > (-16i8) as u8 {
            return 0;
        }
        ret
    }

    fn update_frame_parity(&mut self) {
        if self.s.model <= MODEL_CGB_E {
            self.s.is_odd_frame ^= true;
        }
    }

    /// GB_display_sync
    #[inline]
    pub fn display_sync(&mut self) {
        self.display_run(0, true);
    }

    /// GB_SLEEP for the display unit (divisor 2): returns true if the state
    /// machine must suspend with `state` as its resume point.
    #[inline]
    fn dsleep(&mut self, state: i32, cycles: i32) -> bool {
        self.s.display_cycles = self.s.display_cycles.wrapping_sub(cycles.wrapping_mul(2));
        if self.s.display_cycles <= 0 {
            self.s.display_state = state;
            return true;
        }
        false
    }

    /// GB_BATCHPOINT for the display unit: true if the state machine must
    /// suspend.
    #[inline]
    fn dbatchpoint(&mut self, allow_batching: bool, state: i32, cycles: i32) -> bool {
        if allow_batching && self.s.display_cycles < cycles * 2 {
            self.s.display_state = state;
            return true;
        }
        false
    }

    fn fill_rest_of_line_white(&mut self) {
        /* Mode 3 abort, state 9 */
        if self.s.current_line < LINES {
            let mut dest = self.screen_index();
            let color = if self.is_cgb { self.convert_rgb15(0x7FFF) } else { self.background_palettes_rgb[4] };
            while self.s.lcd_x < 160 {
                self.screen[dest] = color;
                dest += 1;
                self.s.lcd_x += 1;
            }
        }
    }

    /// GB_display_run
    pub fn display_run(&mut self, mut cycles: u32, mut force: bool) {
        if self.s.wy_triggered {
            self.s.wy_check_scheduled = false;
        } else if self.s.wy_check_scheduled {
            force = true;
            let cycles_to_check: u32 = if self.s.cgb_double_speed {
                8 - ((self.s.wy_check_modulo as u32 + 6) & 7)
            } else if self.is_cgb {
                8 - ((self.s.wy_check_modulo as u32) & 7)
            } else {
                8 - ((self.s.wy_check_modulo as u32 + 2) & 7)
            };

            if cycles >= cycles_to_check {
                self.s.wy_check_scheduled = false;
                self.display_run(cycles_to_check, true);
                self.wy_check();
                if self.s.display_state == 21 && self.is_cgb && !self.s.cgb_double_speed {
                    self.s.wy_just_checked = true;
                }
                cycles -= cycles_to_check;
            }
        }

        if (self.s.io[IO_LCDC] & LCDC_ENABLE) != 0
            && ((self.s.cycles_for_line as u32 * 2)
                .wrapping_add(cycles)
                .wrapping_add(self.s.display_cycles as u32) as i32)
                > LINE_LENGTH * 2
        {
            let first_batch = ((LINE_LENGTH * 2) as u32)
                .wrapping_sub(self.s.cycles_for_line as u32 * 2)
                .wrapping_add(self.s.display_cycles as u32);
            self.display_run(first_batch, force);
            cycles = cycles.wrapping_sub(first_batch);
            if self.s.display_state == 22 {
                self.s.io[IO_STAT] &= !3;
                self.s.mode_for_interrupt = 0;
                self.stat_update();
            }
            self.s.display_state = 9;
            self.s.display_cycles = 0;
        }
        if self.s.delayed_glitch_hblank_interrupt && cycles != 0 && self.s.current_line < LINES {
            self.s.delayed_glitch_hblank_interrupt = false;
            self.s.mode_for_interrupt = 0;
            self.stat_update();
            self.s.mode_for_interrupt = 3;
        }
        self.s.cycles_since_vblank_callback = self.s.cycles_since_vblank_callback.wrapping_add(cycles / 2);

        self.s.frame_parity_ticks = self.s.frame_parity_ticks.wrapping_add(cycles);
        self.s.wy_check_modulo = self.s.wy_check_modulo.wrapping_add(cycles as u8);

        if cycles < self.s.frame_repeat_countdown {
            self.s.frame_repeat_countdown -= cycles;
        } else {
            self.s.frame_repeat_countdown = 0;
        }

        /* The PPU does not advance while in STOP mode on the DMG */
        if self.s.stopped && !self.is_cgb {
            if self.s.cycles_since_vblank_callback >= LCDC_PERIOD {
                self.display_vblank(VBLANK_ARTIFICIAL);
            }
            return;
        }

        /* GB_BATCHABLE_STATE_MACHINE(gb, display, cycles, 2, !force) */
        let allow_batching = !force;
        self.s.display_cycles = (self.s.display_cycles as u32).wrapping_add(cycles) as i32;
        if self.s.display_cycles <= 0 {
            return;
        }

        let mut st = match self.s.display_state {
            1 | 2 | 3 | 4 | 5 | 6 | 7 | 8 | 9 | 10 | 11 | 12 | 13 | 14 | 15 | 16 | 17 | 19 | 20 | 21 | 22 | 23 | 24
            | 26 | 27 | 28 | 29 | 31 | 32 | 33 | 34 | 35 | 36 | 37 | 38 | 39 | 40 | 41 | 42 | 43 => {
                self.s.display_state
            }
            _ => DS_ENTRY,
        };

        macro_rules! sleep {
            ($state:expr, $cycles:expr) => {
                if self.dsleep($state, $cycles) {
                    return;
                }
            };
        }

        loop {
            match st {
                DS_ENTRY => {
                    self.s.wy_check_modulo = cycles as u8;
                    self.s.wy_just_checked = false;

                    if self.s.io[IO_LCDC] & LCDC_ENABLE == 0 {
                        st = DS_LCD_OFF_LOOP;
                        continue;
                    }

                    if !self.is_cgb {
                        sleep!(23, 1);
                    }
                    st = 23;
                }
                DS_LCD_OFF_LOOP => {
                    if self.s.cycles_since_vblank_callback < LCDC_PERIOD {
                        let c = (LCDC_PERIOD - self.s.cycles_since_vblank_callback) as i32;
                        sleep!(1, c);
                    }
                    st = 1;
                }
                1 => {
                    self.update_frame_parity(); // TODO: test actual timing
                    self.display_vblank(VBLANK_LCD_OFF);
                    st = DS_LCD_OFF_LOOP;
                }
                23 => {
                    /* Handle mode 2 on the very first line 0 */
                    self.s.current_line = 0;
                    self.s.window_y = 0xFF;
                    self.s.wy_triggered = false;
                    self.s.position_in_line = (-16i8) as u8;
                    self.s.line_has_fractional_scrolling = false;

                    self.s.ly_for_comparison = 0;
                    self.s.io[IO_STAT] &= !3;
                    self.s.mode_for_interrupt = 0xFF;
                    self.s.oam_read_blocked = false;
                    self.s.vram_read_blocked = false;
                    self.s.oam_write_blocked = false;
                    self.s.vram_write_blocked = false;
                    self.s.cgb_palettes_blocked = false;
                    self.s.cycles_for_line = (MODE2_LENGTH - 4) as u16;
                    self.stat_update();
                    sleep!(2, MODE2_LENGTH - 4);
                    st = 2;
                }
                2 => {
                    self.s.oam_write_blocked = true;
                    self.s.cycles_for_line += 2;
                    self.stat_update();
                    sleep!(34, 2);
                    st = 34;
                }
                34 => {
                    self.s.n_visible_objs = 0;
                    self.s.orig_n_visible_objs = 0;
                    self.s.cycles_for_line += 8; // Mode 0 is shorter on the first line 0

                    self.s.io[IO_STAT] &= !3;
                    self.s.io[IO_STAT] |= 3;
                    self.s.mode_for_interrupt = 3;

                    self.s.oam_write_blocked = true;
                    self.s.oam_read_blocked = true;
                    self.s.vram_read_blocked = self.s.cgb_double_speed;
                    self.s.vram_write_blocked = self.s.cgb_double_speed;
                    if !self.is_cgb {
                        self.s.vram_read_blocked = true;
                        self.s.vram_write_blocked = true;
                    }
                    self.s.cycles_for_line += 2;
                    sleep!(37, 2);
                    st = 37;
                }
                37 => {
                    self.s.cgb_palettes_blocked = true;
                    self.s.cycles_for_line += 3;
                    sleep!(38, 3);
                    st = 38;
                }
                38 => {
                    self.s.vram_read_blocked = true;
                    self.s.vram_write_blocked = true;
                    self.s.wx_triggered = false;
                    st = DS_MODE3_START;
                }
                DS_DISPLAY9 => {
                    // Mode 3 abort (display9)
                    self.fill_rest_of_line_white();
                    self.s.n_visible_objs = self.s.orig_n_visible_objs;
                    self.s.current_line = self.s.current_line.wrapping_add(1);
                    self.wy_check();
                    self.s.cycles_for_line = 0;
                    if self.s.current_line != LINES {
                        self.s.cycles_for_line = 2;
                        sleep!(28, 2);
                        st = 28;
                        continue;
                    } else {
                        if self.s.position_in_line >= 156 && self.s.position_in_line < (-16i8) as u8 {
                            self.s.delayed_glitch_hblank_interrupt = true;
                        }
                        self.s.position_in_line = (-16i8) as u8;
                        self.s.line_has_fractional_scrolling = false;
                        st = DS_LINE_LOOP;
                        continue;
                    }
                }
                28 => {
                    self.s.io[IO_LY] = self.s.current_line;
                    if self.s.position_in_line >= 156 && self.s.position_in_line < (-16i8) as u8 {
                        self.s.delayed_glitch_hblank_interrupt = true;
                    }
                    self.stat_update();
                    self.s.position_in_line = (-15i8) as u8;
                    st = DS_MODE3_START;
                }
                DS_LINE_LOOP => {
                    /* while (true) { for (; current_line < LINES; ...) */
                    if self.s.current_line >= LINES {
                        st = DS_VBLANK_LOOP;
                        continue;
                    }
                    self.wy_check();

                    self.s.oam_write_blocked = self.is_cgb && !self.s.cgb_double_speed;
                    self.s.accessed_oam_row = 0;

                    sleep!(35, 2);
                    st = 35;
                }
                35 => {
                    self.s.oam_write_blocked = self.is_cgb;

                    sleep!(6, 1);
                    st = 6;
                }
                6 => {
                    self.s.io[IO_LY] = self.s.current_line;
                    self.s.oam_read_blocked = !self.s.cgb_double_speed || self.s.model >= MODEL_CGB_D;
                    self.s.ly_for_comparison = if self.s.current_line != 0 { 0xFFFF } else { 0 };

                    /* The OAM STAT interrupt occurs 1 T-cycle before STAT actually changes, except on line 0. */
                    if self.s.current_line != 0 {
                        self.s.mode_for_interrupt = 2;
                        self.s.io[IO_STAT] &= !3;
                    } else if !self.is_cgb {
                        self.s.io[IO_STAT] &= !3;
                    }
                    self.stat_update();

                    sleep!(7, 1);
                    st = 7;
                }
                7 => {
                    self.s.oam_read_blocked = true;
                    self.s.io[IO_STAT] &= !3;
                    self.s.io[IO_STAT] |= 2;
                    self.s.mode_for_interrupt = 2;
                    self.s.oam_write_blocked = true;
                    self.s.ly_for_comparison = self.s.current_line as u16;
                    self.wy_check();

                    self.stat_update();
                    self.s.mode_for_interrupt = 0xFF;
                    self.stat_update();
                    self.s.n_visible_objs = 0;
                    self.s.orig_n_visible_objs = 0;

                    if !self.is_dma_active() && !self.s.oam_ppu_blocked {
                        st = 5;
                        continue;
                    }
                    self.s.oam_search_index = 0;
                    st = DS_OAM_LOOP;
                }
                5 => {
                    /* GB_BATCHPOINT(gb, display, 5, 80) */
                    if self.dbatchpoint(allow_batching, 5, 80) {
                        return;
                    }
                    self.s.oam_search_index = 0;
                    st = DS_OAM_LOOP;
                }
                DS_OAM_LOOP => {
                    if self.s.oam_search_index >= 40 {
                        st = DS_OAM_DONE;
                        continue;
                    }
                    if self.is_cgb {
                        self.add_object_from_index(self.s.oam_search_index);
                        /* The CGB does not care about the accessed OAM row as there's no OAM bug */
                    }
                    sleep!(8, 2);
                    st = 8;
                }
                8 => {
                    if !self.is_cgb {
                        self.add_object_from_index(self.s.oam_search_index);
                        self.s.accessed_oam_row = (self.s.oam_search_index & !1).wrapping_mul(4).wrapping_add(8);
                    }
                    if self.s.oam_search_index == 37 {
                        self.s.vram_read_blocked = !self.is_cgb;
                        self.s.vram_write_blocked = false;
                        self.s.cgb_palettes_blocked = false;
                        self.s.oam_write_blocked = self.is_cgb;
                    }
                    self.s.oam_search_index += 1;
                    st = DS_OAM_LOOP;
                }
                DS_OAM_DONE => {
                    self.s.cycles_for_line = (MODE2_LENGTH + 4) as u16;
                    self.s.orig_n_visible_objs = self.s.n_visible_objs;
                    self.s.accessed_oam_row = 0xFF;
                    self.s.io[IO_STAT] &= !3;
                    self.s.io[IO_STAT] |= 3;
                    self.s.mode_for_interrupt = 3;
                    self.s.vram_read_blocked = true;
                    self.s.vram_write_blocked = true;
                    self.s.cgb_palettes_blocked = false;
                    self.s.oam_write_blocked = true;
                    self.s.oam_read_blocked = true;

                    self.stat_update();

                    self.s.cycles_for_line += 3;
                    sleep!(10, 3);
                    st = 10;
                }
                10 => {
                    self.s.cgb_palettes_blocked = true;
                    self.s.cycles_for_line += 2;
                    sleep!(32, 2);
                    st = 32;
                }
                32 => {
                    st = DS_MODE3_START;
                }
                DS_MODE3_START => {
                    self.s.disable_window_pixel_insertion_glitch = false;

                    self.s.bg_fifo.clear();
                    self.s.oam_fifo.clear();
                    /* Fill the FIFO with 8 pixels of "junk", it's going to be dropped anyway. */
                    self.s.bg_fifo.push_bg_row(0, 0, 0, false, false);
                    self.s.lcd_x = 0;

                    /* The actual rendering cycle */
                    self.s.fetcher_state = FETCHER_GET_TILE_T1;
                    self.s.mode3_batching_length = self.mode3_batching_length();
                    if self.s.mode3_batching_length != 0 {
                        st = 3;
                        continue;
                    }
                    st = DS_MODE3_LOOP;
                }
                3 => {
                    /* GB_BATCHPOINT(gb, display, 3, gb->mode3_batching_length) */
                    let len = self.s.mode3_batching_length as i32;
                    if self.dbatchpoint(allow_batching, 3, len) {
                        return;
                    }
                    if self.s.display_cycles / 2 >= len {
                        // Successfully batched!
                        self.s.lcd_x = 160;
                        self.s.position_in_line = 160;
                        self.s.cycles_for_line += self.s.mode3_batching_length;
                        self.render_line();
                        sleep!(4, len);
                        st = DS_SKIP_SLOW_MODE3;
                        continue;
                    }
                    st = DS_MODE3_LOOP;
                }
                4 => {
                    st = DS_SKIP_SLOW_MODE3;
                }
                // Every dot of mode 3 goes through these in this order, so each leads on to the next.
                21 | DS_MODE3_LOOP | DS_WINDOW_ACTIVATE_END | DS_AFTER_WINDOW | DS_OBJ_LOOP | DS_ABORT_OBJ => {
                    if st == 21 {
                        if self.s.wx_166_interrupt_glitch {
                            self.s.mode_for_interrupt = 0;
                            self.stat_update();
                        }
                        st = DS_MODE3_LOOP;
                    }
                    if st == DS_MODE3_LOOP {
                        /* Handle window */
                        self.s.wx_166_interrupt_glitch = false;
                        if self.s.wy_just_checked {
                            self.s.wy_just_checked = false;
                        } else if !self.s.wx_triggered
                            && self.s.wy_triggered
                            && (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) != 0
                        {
                            let mut should_activate_window = false;
                            let wx = self.s.io[IO_WX];
                            if wx == 0 {
                                if self.s.position_in_line == (-7i8) as u8 {
                                    should_activate_window = true;
                                } else if self.s.position_in_line == (-16i8) as u8 && (self.s.io[IO_SCX] & 7) != 0 {
                                    should_activate_window = true;
                                } else if self.s.position_in_line >= (-15i8) as u8
                                    && self.s.position_in_line <= (-8i8) as u8
                                {
                                    should_activate_window = true;
                                }
                            } else if (wx as u32) < 166 + self.is_cgb as u32 {
                                if wx == self.s.position_in_line.wrapping_add(7) {
                                    should_activate_window = true;
                                } else if !self.is_cgb
                                    && wx == self.s.position_in_line.wrapping_add(6)
                                    && !self.wx_just_changed
                                {
                                    should_activate_window = true;
                                    /* LCD-PPU horizontal desync! DMG family, not SGB */
                                    if self.s.lcd_x > 0 {
                                        self.s.lcd_x -= 1;
                                    }
                                }
                            }

                            if should_activate_window {
                                self.s.window_y = self.s.window_y.wrapping_add(1);
                                self.s.window_tile_x = 0;
                                self.s.bg_fifo.clear();
                                /* TODO: Verify fetcher access timings in this case */
                                if self.s.io[IO_WX] == 0 && (self.s.io[IO_SCX] & 7) != 0 && !self.is_cgb {
                                    self.s.cycles_for_line += 1;
                                    sleep!(42, 1);
                                    st = 42;
                                    continue;
                                } else if self.s.io[IO_WX] == 166 {
                                    self.s.wx_166_interrupt_glitch = true;
                                }
                                st = DS_WINDOW_ACTIVATE_END;
                                continue;
                            } else if !self.is_cgb
                                && self.s.io[IO_WX] == 166
                                && self.s.io[IO_WX] == self.s.position_in_line.wrapping_add(7)
                            {
                                self.s.window_y = self.s.window_y.wrapping_add(1);
                            }
                        }
                        st = DS_AFTER_WINDOW;
                    }
                    if st == DS_WINDOW_ACTIVATE_END {
                        self.s.wx_triggered = true;
                        self.s.fetcher_state = FETCHER_GET_TILE_T1;
                        self.s.window_is_being_fetched = true;
                        st = DS_AFTER_WINDOW;
                    }
                    if st == DS_AFTER_WINDOW {
                        if self.s.io[IO_WX] == self.s.position_in_line.wrapping_add(7)
                            && (!self.is_cgb || self.s.io[IO_WX] == 0)
                            && self.s.wx_triggered
                            && !self.s.window_is_being_fetched
                            && self.s.fetcher_state == FETCHER_GET_TILE_T1
                            && self.s.bg_fifo.size == 8
                        {
                            // Insert a pixel right at the FIFO's end
                            self.s.insert_bg_pixel = true;
                        }

                        /* Handle objects */
                        while self.s.n_visible_objs != 0
                            && self.s.objects_x[self.s.n_visible_objs as usize - 1] < self.x_for_object_match()
                        {
                            self.s.n_visible_objs -= 1;
                        }

                        self.s.during_object_fetch = true;
                        st = DS_OBJ_LOOP;
                    }
                    if st == DS_OBJ_LOOP {
                        if self.s.n_visible_objs != 0
                            && ((self.s.io[IO_LCDC] & LCDC_OBJ_EN) != 0 || self.is_cgb)
                            && self.s.objects_x[self.s.n_visible_objs as usize - 1] == self.x_for_object_match()
                        {
                            st = DS_OBJ_FETCH_WAIT;
                        } else {
                            st = DS_ABORT_OBJ;
                        }
                    }
                    if st == DS_ABORT_OBJ {
                        self.s.object_fetch_aborted = false;
                        self.s.during_object_fetch = false;

                        self.render_pixel_if_possible();
                        self.advance_fetcher_state_machine(&mut cycles);
                        if self.s.position_in_line == 160 {
                            st = DS_SKIP_SLOW_MODE3;
                            continue;
                        }

                        self.s.cycles_for_line += 1;
                        sleep!(21, 1);
                        st = 21;
                    }
                }
                42 => {
                    st = DS_WINDOW_ACTIVATE_END;
                }
                DS_OBJ_FETCH_WAIT => {
                    if self.s.fetcher_state < FETCHER_GET_TILE_DATA_HIGH_T2 || self.s.bg_fifo.size == 0 {
                        self.advance_fetcher_state_machine(&mut cycles);
                        self.s.cycles_for_line += 1;
                        sleep!(27, 1);
                        st = 27;
                        continue;
                    }

                    /* TODO: Can this be deleted?  { */
                    self.advance_fetcher_state_machine(&mut cycles);
                    self.s.cycles_for_line += 1;
                    sleep!(41, 1);
                    st = 41;
                }
                27 => {
                    if self.s.object_fetch_aborted {
                        st = DS_ABORT_OBJ;
                        continue;
                    }
                    st = DS_OBJ_FETCH_WAIT;
                }
                41 => {
                    if self.s.object_fetch_aborted {
                        st = DS_ABORT_OBJ;
                        continue;
                    }
                    /* } */

                    self.advance_fetcher_state_machine(&mut cycles);
                    self.dma_sync(&mut cycles);
                    let obj = self.s.visible_objs[self.s.n_visible_objs as usize - 1];
                    self.s.mode2_y_bus = self.ppu_oam_read(obj.wrapping_mul(4).wrapping_add(2));
                    self.s.mode2_x_bus = self.ppu_oam_read(obj.wrapping_mul(4).wrapping_add(3));

                    self.s.cycles_for_line += 2;
                    sleep!(20, 2);
                    st = 20;
                }
                20 => {
                    if self.s.object_fetch_aborted {
                        st = DS_ABORT_OBJ;
                        continue;
                    }

                    /* TODO: timing not verified */
                    self.dma_sync(&mut cycles);
                    let n = self.s.n_visible_objs as usize - 1;
                    self.s.object_low_line_address =
                        self.get_object_line_address(self.s.objects_y[n], self.s.mode2_y_bus, self.s.mode2_x_bus);
                    self.s.object_tile_data[0] = self.ppu_vram_read(self.s.object_low_line_address);

                    self.s.cycles_for_line += 2;
                    sleep!(39, 2);
                    st = 39;
                }
                39 => {
                    if self.s.object_fetch_aborted {
                        st = DS_ABORT_OBJ;
                        continue;
                    }

                    self.s.during_object_fetch = false;
                    self.s.cycles_for_line += 1;
                    let n = self.s.n_visible_objs as usize - 1;
                    self.s.object_low_line_address =
                        self.get_object_line_address(self.s.objects_y[n], self.s.mode2_y_bus, self.s.mode2_x_bus);

                    self.dma_sync(&mut cycles);
                    self.s.object_tile_data[1] = self.ppu_vram_read(self.s.object_low_line_address.wrapping_add(1));
                    sleep!(40, 1);
                    st = 40;
                }
                40 => {
                    let flags = self.s.mode2_x_bus;
                    let mut palette: u8 = if flags & 0x10 != 0 { 1 } else { 0 };
                    if self.s.cgb_mode {
                        palette = flags & 0x7;
                    }
                    let n = self.s.n_visible_objs as usize - 1;
                    let priority =
                        if self.s.object_priority == OBJECT_PRIORITY_INDEX { self.s.visible_objs[n] } else { 0 };
                    let (d0, d1) = (self.s.object_tile_data[0], self.s.object_tile_data[1]);
                    self.s.oam_fifo.overlay_object_row(d0, d1, palette, flags & 0x80 != 0, priority, flags & 0x20 != 0);

                    self.s.data_for_sel_glitch = if self.s.vram_ppu_blocked {
                        0xFF
                    } else {
                        self.vram[self.s.object_low_line_address as usize + 1]
                    };
                    self.s.n_visible_objs -= 1;
                    st = DS_OBJ_LOOP;
                }
                DS_SKIP_SLOW_MODE3 => {
                    self.s.position_in_line = (-16i8) as u8;
                    self.s.line_has_fractional_scrolling = false;

                    if self.s.fetcher_state == FETCHER_GET_TILE_DATA_HIGH_T1
                        || self.s.fetcher_state == FETCHER_GET_TILE_DATA_HIGH_T2
                    {
                        // Make sure current_tile_data[1] holds the last tile data byte read
                        self.s.current_tile_data[1] = self.s.current_tile_data[0];
                    }
                    while self.s.lcd_x != 160 {
                        /* Oh no! The PPU and LCD desynced! Fill the rest of the line with the last color. */
                        let dest = self.screen_index();
                        self.screen[dest] =
                            if self.s.lcd_x == 0 { self.background_palettes_rgb[0] } else { self.screen[dest - 1] };
                        self.s.lcd_x = self.s.lcd_x.wrapping_add(1);
                    }

                    /* TODO: Verify timing { */
                    if self.s.current_line == 143 {
                        self.s.window_y = 0xFF;
                    }
                    if !self.is_cgb
                        && self.s.wy_triggered
                        && (self.s.io[IO_LCDC] & LCDC_WIN_ENABLE) != 0
                        && self.s.io[IO_WX] == 166
                    {
                        self.s.wx_triggered = true;
                        self.s.window_tile_x = 1;
                        self.s.window_y = self.s.window_y.wrapping_add(1);
                    } else {
                        self.s.wx_triggered = false;
                    }
                    /* } */

                    if !self.s.cgb_double_speed {
                        self.s.io[IO_STAT] &= !3;
                        self.s.mode_for_interrupt = 0;
                        self.s.oam_read_blocked = self.s.model >= MODEL_CGB_D;
                        self.s.vram_read_blocked = false;
                        self.s.oam_write_blocked = false;
                        self.s.vram_write_blocked = false;
                    }

                    self.s.cycles_for_line += 1;
                    sleep!(22, 1);
                    st = 22;
                }
                22 => {
                    self.s.io[IO_STAT] &= !3;
                    self.s.mode_for_interrupt = 0;
                    self.s.oam_read_blocked = false;
                    self.s.vram_read_blocked = false;
                    self.s.oam_write_blocked = false;
                    self.s.vram_write_blocked = false;
                    self.stat_update();

                    /* Todo: Measure this value */
                    self.s.cycles_for_line += 2;
                    sleep!(33, 2);
                    st = 33;
                }
                33 => {
                    self.s.cgb_palettes_blocked = !self.s.cgb_double_speed;

                    if self.s.hdma_on_hblank && !self.s.halted && !self.s.stopped {
                        self.s.hdma_on = true;
                    }

                    self.s.cycles_for_line += 2;
                    sleep!(36, 2);
                    st = 36;
                }
                36 => {
                    self.s.cgb_palettes_blocked = false;

                    if self.s.cycles_for_line as i32 > LINE_LENGTH - 2 {
                        self.s.cycles_for_line = 0;
                        sleep!(43, LINE_LENGTH - self.s.cycles_for_line as i32);
                        st = 43;
                        continue;
                    }

                    {
                        let cycles_for_line = self.s.cycles_for_line as i32;
                        self.s.cycles_for_line = 0;
                        sleep!(11, LINE_LENGTH - cycles_for_line - 2);
                    }
                    st = 11;
                }
                43 => {
                    st = DS_DISPLAY9;
                }
                11 => {
                    self.s.cycles_for_line = 0;
                    sleep!(31, 2);
                    st = 31;
                }
                31 => {
                    if self.s.current_line != LINES - 1 {
                        self.s.mode_for_interrupt = 2;
                    }

                    // Todo: unverified timing
                    self.s.current_lcd_line = self.s.current_lcd_line.wrapping_add(1);

                    self.s.current_line = self.s.current_line.wrapping_add(1);
                    st = DS_LINE_LOOP;
                }
                DS_VBLANK_LOOP => {
                    /* Lines 144 - 152 */
                    if self.s.current_line >= VIRTUAL_LINES - 1 {
                        st = DS_LINE153;
                        continue;
                    }
                    self.s.ly_for_comparison = 0xFFFF;
                    self.stat_update();
                    sleep!(26, 2);
                    st = 26;
                }
                26 => {
                    self.s.io[IO_LY] = self.s.current_line;
                    if self.s.current_line == LINES && !self.s.stat_interrupt_line && (self.s.io[IO_STAT] & 0x20) != 0 {
                        self.s.io[IO_IF] |= 2;
                    }
                    sleep!(12, 2);
                    st = 12;
                }
                12 => {
                    if self.s.delayed_glitch_hblank_interrupt {
                        self.s.delayed_glitch_hblank_interrupt = false;
                        self.s.mode_for_interrupt = 0;
                    }
                    self.s.ly_for_comparison = self.s.current_line as u16;
                    self.stat_update();
                    sleep!(24, 1);
                    st = 24;
                }
                24 => {
                    if self.s.current_line == LINES {
                        /* Entering VBlank state triggers the OAM interrupt */
                        self.s.io[IO_STAT] &= !3;
                        self.s.io[IO_STAT] |= 1;
                        self.s.io[IO_IF] |= 1;
                        if !self.s.stat_interrupt_line && (self.s.io[IO_STAT] & 0x20) != 0 {
                            self.s.io[IO_IF] |= 2;
                        }
                        self.s.mode_for_interrupt = 1;
                        self.stat_update();

                        if self.s.frame_skip_state == FRAMESKIP_LCD_TURNED_ON {
                            if self.is_cgb {
                                self.display_vblank(VBLANK_NORMAL);
                                self.s.frame_skip_state = FRAMESKIP_FIRST_FRAME_RENDERED;
                            } else {
                                self.update_frame_parity(); // TODO: test actual timing
                                self.display_vblank(VBLANK_NORMAL);
                                self.s.frame_skip_state = FRAMESKIP_FIRST_FRAME_RENDERED;
                            }
                        } else {
                            self.update_frame_parity(); // TODO: test actual timing
                            self.display_vblank(VBLANK_NORMAL);
                        }
                    }

                    /* 3640 is just a few cycles less than 4 lines */
                    self.s.frame_repeat_countdown = LINES as u32 * LINE_LENGTH as u32 * 2 + 3640; // 8MHz units
                    if (self.s.display_cycles as u32) < self.s.frame_repeat_countdown {
                        self.s.frame_repeat_countdown -= self.s.display_cycles as u32;
                    } else {
                        self.s.frame_repeat_countdown = 0;
                    }

                    sleep!(13, LINE_LENGTH - 5);
                    st = 13;
                }
                13 => {
                    self.s.current_line = self.s.current_line.wrapping_add(1);
                    st = DS_VBLANK_LOOP;
                }
                DS_LINE153 => {
                    /* Lines 153 */
                    self.s.ly_for_comparison = 0xFFFF;
                    self.stat_update();
                    sleep!(19, 2);
                    st = 19;
                }
                19 => {
                    self.s.io[IO_LY] = 153;
                    sleep!(14, if self.s.model > MODEL_CGB_C { 2 } else { 4 });
                    st = 14;
                }
                14 => {
                    if self.s.model <= MODEL_CGB_C && !self.s.cgb_double_speed {
                        self.s.io[IO_LY] = 0;
                    }
                    self.s.ly_for_comparison = 153;
                    self.stat_update();
                    sleep!(15, if self.s.model > MODEL_CGB_C { 4 } else { 2 });
                    st = 15;
                }
                15 => {
                    self.s.io[IO_LY] = 0;
                    self.s.ly_for_comparison =
                        if self.s.model > MODEL_CGB_C || self.s.cgb_double_speed { 153 } else { 0xFFFF };
                    self.stat_update();
                    sleep!(16, 4);
                    st = 16;
                }
                16 => {
                    self.s.ly_for_comparison = 0;
                    self.stat_update();
                    sleep!(29, 12); /* Writing to LYC during this period on a CGB has side effects */
                    st = 29;
                }
                29 => {
                    sleep!(17, LINE_LENGTH - 24);
                    st = 17;
                }
                17 => {
                    self.s.current_line = 0;
                    self.s.wy_triggered = false;

                    // TODO: not the correct timing
                    self.s.current_lcd_line = 0;
                    st = DS_LINE_LOOP;
                }
                _ => unreachable!("display state {}", st),
            }
        }
    }
}
