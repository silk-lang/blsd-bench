//! Emulator state (SameBoy's GB_gameboy_t) plus init, reset, ROM loading and
//! GB_run (gb.c), for the DMG-B and CGB-E models.

use crate::apu::{Apu, ApuOutput};
use crate::display::Fifo;
use crate::host::Host;
use crate::mbc::{CartType, CART_DEFS};

pub const MODEL_DMG_B: u32 = 0x002;
pub const MODEL_CGB_C: u32 = 0x203;
pub const MODEL_CGB_D: u32 = 0x204;
pub const MODEL_CGB_E: u32 = 0x205;
pub const MODEL_FAMILY_MASK: u32 = 0xF00;
pub const MODEL_CGB_FAMILY: u32 = 0x200;

pub const LCDC_PERIOD: u32 = 70224;
pub const CPU_FREQUENCY: u32 = 0x400000;

pub const VBLANK_NORMAL: u8 = 0;
pub const VBLANK_LCD_OFF: u8 = 1;
pub const VBLANK_ARTIFICIAL: u8 = 2;
pub const VBLANK_REPEAT: u8 = 3;

pub const REG_AF: usize = 0;
pub const REG_BC: usize = 1;
pub const REG_DE: usize = 2;
pub const REG_HL: usize = 3;
pub const REG_SP: usize = 4;
pub const REG_PC: usize = 5;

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

pub const IO_JOYP: usize = 0x00;
pub const IO_SB: usize = 0x01;
pub const IO_SC: usize = 0x02;
pub const IO_DIV: usize = 0x04;
pub const IO_TIMA: usize = 0x05;
pub const IO_TMA: usize = 0x06;
pub const IO_TAC: usize = 0x07;
pub const IO_IF: usize = 0x0F;
pub const IO_NR10: usize = 0x10;
pub const IO_NR11: usize = 0x11;
pub const IO_NR12: usize = 0x12;
pub const IO_NR13: usize = 0x13;
pub const IO_NR14: usize = 0x14;
pub const IO_NR21: usize = 0x16;
pub const IO_NR22: usize = 0x17;
pub const IO_NR23: usize = 0x18;
pub const IO_NR24: usize = 0x19;
pub const IO_NR30: usize = 0x1A;
pub const IO_NR31: usize = 0x1B;
pub const IO_NR32: usize = 0x1C;
pub const IO_NR33: usize = 0x1D;
pub const IO_NR34: usize = 0x1E;
pub const IO_NR41: usize = 0x20;
pub const IO_NR42: usize = 0x21;
pub const IO_NR43: usize = 0x22;
pub const IO_NR44: usize = 0x23;
pub const IO_NR50: usize = 0x24;
pub const IO_NR51: usize = 0x25;
pub const IO_NR52: usize = 0x26;
pub const IO_WAV_START: usize = 0x30;
pub const IO_WAV_END: usize = 0x3F;
pub const IO_LCDC: usize = 0x40;
pub const IO_STAT: usize = 0x41;
pub const IO_SCY: usize = 0x42;
pub const IO_SCX: usize = 0x43;
pub const IO_LY: usize = 0x44;
pub const IO_LYC: usize = 0x45;
pub const IO_DMA: usize = 0x46;
pub const IO_BGP: usize = 0x47;
pub const IO_OBP0: usize = 0x48;
pub const IO_OBP1: usize = 0x49;
pub const IO_WY: usize = 0x4A;
pub const IO_WX: usize = 0x4B;
pub const IO_KEY0: usize = 0x4C;
pub const IO_KEY1: usize = 0x4D;
pub const IO_VBK: usize = 0x4F;
pub const IO_BANK: usize = 0x50;
pub const IO_HDMA1: usize = 0x51;
pub const IO_HDMA2: usize = 0x52;
pub const IO_HDMA3: usize = 0x53;
pub const IO_HDMA4: usize = 0x54;
pub const IO_HDMA5: usize = 0x55;
pub const IO_RP: usize = 0x56;
pub const IO_BGPI: usize = 0x68;
pub const IO_BGPD: usize = 0x69;
pub const IO_OBPI: usize = 0x6A;
pub const IO_OBPD: usize = 0x6B;
pub const IO_OPRI: usize = 0x6C;
pub const IO_SVBK: usize = 0x70;
pub const IO_PSWX: usize = 0x72;
pub const IO_PSWY: usize = 0x73;
pub const IO_PSW: usize = 0x74;
pub const IO_PGB: usize = 0x75;
pub const IO_PCM12: usize = 0x76;
pub const IO_PCM34: usize = 0x77;

pub const TIMA_RUNNING: u8 = 0;
pub const TIMA_RELOADING: u8 = 1;
pub const TIMA_RELOADED: u8 = 2;

pub const FRAMESKIP_LCD_TURNED_ON: u8 = 0;
pub const FRAMESKIP_FIRST_FRAME_RENDERED: u8 = 1;

pub const OBJECT_PRIORITY_X: u8 = 0;
pub const OBJECT_PRIORITY_INDEX: u8 = 1;

/// In SameBoy, `oam[0xA0]` is immediately followed by
/// `background_palettes_data[0x40]` and `object_palettes_data[0x40]`, and the
/// OAM-bug code indexes past the end of `oam`. The three arrays are therefore
/// kept in one buffer with these offsets.
pub const OAM_SIZE: usize = 0xA0;
pub const BG_PALETTES: usize = 0xA0;
pub const OBJ_PALETTES: usize = 0xE0;
pub const OAM_BLOCK_SIZE: usize = 0x120;

pub const SCREEN_SIZE: usize = 256 * 224;

/// Everything SameBoy's GB_reset_internal clears (the sections before
/// `unsaved`), except the MBC and RTC sections which are handled separately.
#[derive(Clone)]
pub struct State {
    /* core_state */
    pub regs: [u16; 6],
    pub ime: bool,
    pub interrupt_enable: u8,
    pub cgb_ram_bank: u8,
    pub model: u32,
    pub cgb_mode: bool,
    pub cgb_double_speed: bool,
    pub halted: bool,
    pub stopped: bool,
    pub boot_rom_finished: bool,
    pub ime_toggle: bool,
    pub halt_bug: bool,
    pub just_halted: bool,
    pub infrared_input: bool,
    pub ram_size: u32,
    pub ir_warmup: i32,
    pub effective_ir_input: bool,
    pub address_bus: u16,
    pub data_bus: u8,
    pub data_bus_decay_countdown: u32,
    pub ir_decay: i32,

    /* dma */
    pub hdma_on: bool,
    pub hdma_on_hblank: bool,
    pub hdma_steps_left: u8,
    pub hdma_current_src: u16,
    pub hdma_current_dest: u16,
    pub dma_current_dest: u8,
    pub dma_current_src: u16,
    pub dma_cycles: u16,
    pub dma_cycles_modulo: i8,
    pub dma_ppu_vram_conflict: bool,
    pub dma_ppu_vram_conflict_addr: u16,
    pub allow_hdma_on_wake: bool,
    pub dma_restarting: bool,

    /* hram */
    pub hram: [u8; 0x7F],
    pub io: [u8; 0x80],

    /* timing */
    pub display_cycles: i32,
    pub display_state: i32,
    pub div_cycles: i32,
    pub div_state: i32,
    pub div_counter: u16,
    pub tima_reload_state: u8,
    pub serial_master_clock: bool,
    pub serial_mask: u8,
    pub double_speed_alignment: u8,
    pub serial_count: u8,
    pub speed_switch_halt_countdown: i32,
    pub speed_switch_countdown: u8,
    pub speed_switch_freeze: u8,
    pub cycles_since_vblank_callback: u32,
    pub lcd_disabled_outside_of_vblank: bool,
    pub mode3_batching_length: u16,
    pub joyp_switching_delay: u8,
    pub joyp_switch_value: u8,

    /* apu */
    pub apu: Apu,

    /* video */
    pub vram_size: u32,
    pub cgb_vram_bank: bool,
    pub oam: [u8; OAM_BLOCK_SIZE],
    pub position_in_line: u8,
    pub stat_interrupt_line: bool,
    pub window_y: u8,
    pub frame_skip_state: u8,
    pub oam_read_blocked: bool,
    pub vram_read_blocked: bool,
    pub oam_write_blocked: bool,
    pub vram_write_blocked: bool,
    pub current_line: u8,
    pub ly_for_comparison: u16,
    pub bg_fifo: Fifo,
    pub oam_fifo: Fifo,
    pub fetcher_y: u8,
    pub cycles_for_line: u16,
    pub current_tile: u8,
    pub current_tile_attributes: u8,
    pub current_tile_data: [u8; 2],
    pub fetcher_state: u8,
    pub window_is_being_fetched: bool,
    pub wx_triggered: bool,
    pub visible_objs: [u8; 10],
    pub objects_x: [u8; 10],
    pub objects_y: [u8; 10],
    pub object_tile_data: [u8; 2],
    pub mode2_y_bus: u8,
    /// Union of mode2_x_bus and object_flags ("They're the same bus").
    pub mode2_x_bus: u8,
    pub n_visible_objs: u8,
    pub orig_n_visible_objs: u8,
    pub oam_search_index: u8,
    pub accessed_oam_row: u8,
    pub mode_for_interrupt: u8,
    pub lyc_interrupt_line: bool,
    pub cgb_palettes_blocked: bool,
    pub current_lcd_line: u8,
    pub object_priority: u8,
    pub oam_ppu_blocked: bool,
    pub vram_ppu_blocked: bool,
    pub cgb_palettes_ppu_blocked: bool,
    pub object_fetch_aborted: bool,
    pub during_object_fetch: bool,
    pub object_low_line_address: u16,
    pub wy_triggered: bool,
    pub window_tile_x: u8,
    pub lcd_x: u8,
    pub is_odd_frame: bool,
    pub last_tile_data_address: u16,
    pub last_tile_index_address: u16,
    pub data_for_sel_glitch: u8,
    pub delayed_glitch_hblank_interrupt: bool,
    pub frame_repeat_countdown: u32,
    pub disable_window_pixel_insertion_glitch: bool,
    pub insert_bg_pixel: bool,
    pub cpu_vram_bus: u8,
    pub frame_parity_ticks: u32,
    pub last_tileset: bool,
    pub cgb_wx_glitch: bool,
    pub line_has_fractional_scrolling: bool,
    pub wy_check_modulo: u8,
    pub wy_check_scheduled: bool,
    pub wy_just_checked: bool,
    pub wx_166_interrupt_glitch: bool,
}

impl State {
    pub fn new() -> State {
        State {
            regs: [0; 6],
            ime: false,
            interrupt_enable: 0,
            cgb_ram_bank: 0,
            model: 0,
            cgb_mode: false,
            cgb_double_speed: false,
            halted: false,
            stopped: false,
            boot_rom_finished: false,
            ime_toggle: false,
            halt_bug: false,
            just_halted: false,
            infrared_input: false,
            ram_size: 0,
            ir_warmup: 0,
            effective_ir_input: false,
            address_bus: 0,
            data_bus: 0,
            data_bus_decay_countdown: 0,
            ir_decay: 0,
            hdma_on: false,
            hdma_on_hblank: false,
            hdma_steps_left: 0,
            hdma_current_src: 0,
            hdma_current_dest: 0,
            dma_current_dest: 0,
            dma_current_src: 0,
            dma_cycles: 0,
            dma_cycles_modulo: 0,
            dma_ppu_vram_conflict: false,
            dma_ppu_vram_conflict_addr: 0,
            allow_hdma_on_wake: false,
            dma_restarting: false,
            hram: [0; 0x7F],
            io: [0; 0x80],
            display_cycles: 0,
            display_state: 0,
            div_cycles: 0,
            div_state: 0,
            div_counter: 0,
            tima_reload_state: 0,
            serial_master_clock: false,
            serial_mask: 0,
            double_speed_alignment: 0,
            serial_count: 0,
            speed_switch_halt_countdown: 0,
            speed_switch_countdown: 0,
            speed_switch_freeze: 0,
            cycles_since_vblank_callback: 0,
            lcd_disabled_outside_of_vblank: false,
            mode3_batching_length: 0,
            joyp_switching_delay: 0,
            joyp_switch_value: 0,
            apu: Apu::default(),
            vram_size: 0,
            cgb_vram_bank: false,
            oam: [0; OAM_BLOCK_SIZE],
            position_in_line: 0,
            stat_interrupt_line: false,
            window_y: 0,
            frame_skip_state: 0,
            oam_read_blocked: false,
            vram_read_blocked: false,
            oam_write_blocked: false,
            vram_write_blocked: false,
            current_line: 0,
            ly_for_comparison: 0,
            bg_fifo: Fifo::default(),
            oam_fifo: Fifo::default(),
            fetcher_y: 0,
            cycles_for_line: 0,
            current_tile: 0,
            current_tile_attributes: 0,
            current_tile_data: [0; 2],
            fetcher_state: 0,
            window_is_being_fetched: false,
            wx_triggered: false,
            visible_objs: [0; 10],
            objects_x: [0; 10],
            objects_y: [0; 10],
            object_tile_data: [0; 2],
            mode2_y_bus: 0,
            mode2_x_bus: 0,
            n_visible_objs: 0,
            orig_n_visible_objs: 0,
            oam_search_index: 0,
            accessed_oam_row: 0,
            mode_for_interrupt: 0,
            lyc_interrupt_line: false,
            cgb_palettes_blocked: false,
            current_lcd_line: 0,
            object_priority: 0,
            oam_ppu_blocked: false,
            vram_ppu_blocked: false,
            cgb_palettes_ppu_blocked: false,
            object_fetch_aborted: false,
            during_object_fetch: false,
            object_low_line_address: 0,
            wy_triggered: false,
            window_tile_x: 0,
            lcd_x: 0,
            is_odd_frame: false,
            last_tile_data_address: 0,
            last_tile_index_address: 0,
            data_for_sel_glitch: 0,
            delayed_glitch_hblank_interrupt: false,
            frame_repeat_countdown: 0,
            disable_window_pixel_insertion_glitch: false,
            insert_bg_pixel: false,
            cpu_vram_bus: 0,
            frame_parity_ticks: 0,
            last_tileset: false,
            cgb_wx_glitch: false,
            line_has_fractional_scrolling: false,
            wy_check_modulo: 0,
            wy_check_scheduled: false,
            wy_just_checked: false,
            wx_166_interrupt_glitch: false,
        }
    }
}

/// SameBoy's `mbc` section (bank registers; the union members used by the
/// supported mappers are separate fields here).
#[derive(Clone, Default)]
pub struct MbcState {
    pub mbc_rom_bank: u16,
    pub mbc_rom0_bank: u16,
    pub mbc_ram_bank: u8,
    pub mbc_ram_size: u32,
    pub mbc_ram_enable: bool,
    pub mbc1_bank_low: u8,  // 5 bits
    pub mbc1_bank_high: u8, // 2 bits
    pub mbc1_mode: u8,      // 1 bit
    pub mbc2_rom_bank: u8,  // 4 bits
    pub mbc3_rom_bank: u8,
    pub mbc3_ram_bank: u8, // 3 bits
    pub mbc5_rom_bank_low: u8,
    pub mbc5_rom_bank_high: u8, // 1 bit
    pub mbc5_ram_bank: u8,      // 4 bits
    pub rumble_strength: u8,
    pub cart_ir: bool,
}

pub struct Gb {
    pub s: State,
    pub mbc: MbcState,

    /* unsaved */
    pub rom: Vec<u8>,
    pub rom_size: u32,
    pub cart: CartType,
    pub mbc1_wiring_mbc1m: bool,
    pub is_mbc30: bool,
    pub pending_cycles: u32,
    pub ram: Vec<u8>,
    pub vram: Vec<u8>,
    pub mbc_ram: Vec<u8>,
    pub screen: Vec<u32>,
    pub background_palettes_rgb: [u32; 0x20],
    pub object_palettes_rgb: [u32; 0x20],
    pub keys: [bool; 8],
    pub joyp_accessed: bool,
    pub joypad_is_stable: bool,
    pub inputs_changed: bool,
    pub cycles_since_last_sync: u64,
    pub clock_rate: u32,
    pub data_bus_decay: u32,
    pub apu_output: ApuOutput,
    pub rgb_encode_set: bool,
    pub boot_rom: [u8; 0x900],
    pub vblank_just_occured: bool,
    pub cycles_since_run: u32,
    pub wx_just_changed: bool,
    pub tile_sel_glitch: bool,
    pub disable_oam_corruption: bool,
    pub in_dma_read: bool,
    pub hdma_in_progress: bool,
    pub returned_open_bus: bool,
    pub addr_for_hdma_conflict: u16,
    pub during_div_write: bool,

    pub is_cgb: bool,
    pub host: Host,
}

/// GB_random() with the random source disabled: always 0.
#[inline]
fn gb_random() -> u8 {
    0
}

fn rounded_rom_size(size: usize) -> usize {
    let mut size = (size + 0x3FFF) & !0x3FFF;
    while size & (size.wrapping_sub(1)) != 0 {
        size |= size >> 1;
        size += 1;
    }
    if size < 0x8000 {
        size = 0x8000;
    }
    size
}

impl Gb {
    /// GB_init
    pub fn new(model: u32, host: Host) -> Box<Gb> {
        let is_cgb = (model & MODEL_FAMILY_MASK) == MODEL_CGB_FAMILY;
        let mut s = State::new();
        s.model = model;
        let (ram, vram) = if is_cgb {
            s.ram_size = 0x1000 * 8;
            s.vram_size = 0x2000 * 2;
            (vec![0u8; 0x1000 * 8], vec![0u8; 0x2000 * 2])
        } else {
            s.ram_size = 0x2000;
            s.vram_size = 0x2000;
            (vec![0u8; 0x2000], vec![0u8; 0x2000])
        };
        let mut gb = Box::new(Gb {
            s,
            mbc: MbcState::default(),
            rom: Vec::new(),
            rom_size: 0,
            cart: CART_DEFS[0],
            mbc1_wiring_mbc1m: false,
            is_mbc30: false,
            pending_cycles: 0,
            ram,
            vram,
            mbc_ram: Vec::new(),
            screen: vec![0u32; SCREEN_SIZE],
            background_palettes_rgb: [0; 0x20],
            object_palettes_rgb: [0; 0x20],
            keys: [false; 8],
            joyp_accessed: false,
            joypad_is_stable: false,
            inputs_changed: false,
            cycles_since_last_sync: 0,
            clock_rate: 0,
            data_bus_decay: 12,
            apu_output: ApuOutput::new(),
            rgb_encode_set: false,
            boot_rom: [0; 0x900],
            vblank_just_occured: false,
            cycles_since_run: 0,
            wx_just_changed: false,
            tile_sel_glitch: false,
            disable_oam_corruption: false,
            in_dma_read: false,
            hdma_in_progress: false,
            returned_open_bus: false,
            addr_for_hdma_conflict: 0,
            during_div_write: false,
            is_cgb,
            host,
        });
        gb.apu_output.max_cycles_per_sample = 0x400;
        gb.reset();
        gb
    }

    fn reset_ram(&mut self) {
        match self.s.model {
            MODEL_CGB_E => {
                for i in 0..self.s.ram_size as usize {
                    self.ram[i] = gb_random();
                }
            }
            _ => {
                for i in 0..self.s.ram_size as usize {
                    self.ram[i] = gb_random();
                    if i & 0x100 != 0 {
                        self.ram[i] &= gb_random();
                    } else {
                        self.ram[i] |= gb_random();
                    }
                }
            }
        }

        /* HRAM */
        if self.is_cgb {
            for i in 0..self.s.hram.len() {
                self.s.hram[i] = gb_random();
            }
        } else {
            for i in 0..self.s.hram.len() {
                if i & 1 != 0 {
                    self.s.hram[i] = gb_random() | gb_random() | gb_random();
                } else {
                    self.s.hram[i] = gb_random() & gb_random() & gb_random();
                }
            }
        }

        /* OAM */
        if !self.is_cgb {
            for i in 0..OAM_SIZE {
                if i & 2 != 0 {
                    self.s.oam[i] = gb_random() & gb_random() & gb_random();
                } else {
                    self.s.oam[i] = gb_random() | gb_random() | gb_random();
                }
            }
        }

        /* Wave RAM */
        if !self.is_cgb {
            for i in 0..(IO_WAV_END - IO_WAV_START) {
                if i & 1 != 0 {
                    self.s.io[IO_WAV_START + i] = gb_random() & gb_random() & gb_random();
                } else {
                    self.s.io[IO_WAV_START + i] = gb_random() | gb_random() | gb_random();
                }
            }
        }

        /* extra_oam is only observable on CGB-D and older CGB models. */

        if self.is_cgb {
            for i in 0..64 {
                self.s.oam[BG_PALETTES + i] = gb_random();
                self.s.oam[OBJ_PALETTES + i] = gb_random();
            }
            for i in 0..32u8 {
                self.palette_changed(true, i * 2);
                self.palette_changed(false, i * 2);
            }
        }

        if !self.cart.has_battery {
            for b in self.mbc_ram.iter_mut() {
                *b = 0xFF;
            }
        }
    }

    /// GB_reset (GB_reset_internal with quick = false)
    pub fn reset(&mut self) {
        let mbc_ram_size = self.mbc.mbc_ram_size;
        let model = self.s.model;
        self.update_clock_rate();
        self.s = State::new();
        self.mbc = MbcState::default();
        self.s.model = model;

        self.reset_mbc();

        self.s.cgb_ram_bank = 1;
        self.s.io[IO_JOYP] = 0xCF;
        self.mbc.mbc_ram_size = mbc_ram_size;
        if self.is_cgb {
            self.s.ram_size = 0x1000 * 8;
            self.s.vram_size = 0x2000 * 2;
            for b in self.vram.iter_mut() {
                *b = 0;
            }
            self.s.cgb_mode = true;
            self.s.object_priority = OBJECT_PRIORITY_INDEX;
        } else {
            self.s.ram_size = 0x2000;
            self.s.vram_size = 0x2000;
            for b in self.vram.iter_mut() {
                *b = 0;
            }
            self.s.object_priority = OBJECT_PRIORITY_X;
            self.update_dmg_palette();
        }

        self.s.serial_mask = 0x80;
        self.s.io[IO_SC] = 0x7E;
        self.s.accessed_oam_row = 0xFF;
        self.s.dma_current_dest = 0xA1;

        self.set_internal_div_counter(8);
        self.s.is_odd_frame = self.s.model > MODEL_CGB_E;

        self.reset_ram();
        let v = if self.is_cgb { 0x00 } else { 0xFF };
        self.s.io[IO_DMA] = v;
        self.s.io[IO_OBP0] = v;
        self.s.io[IO_OBP1] = v;
        self.s.apu.apu_cycles_in_2mhz = true;
    }

    /// GB_update_clock_rate
    pub fn update_clock_rate(&mut self) {
        self.clock_rate = CPU_FREQUENCY;
        let rate = self.apu_output.sample_rate;
        self.set_sample_rate(rate);
    }

    /// GB_load_boot_rom_from_buffer
    pub fn load_boot_rom(&mut self, buffer: &[u8]) {
        let size = buffer.len().min(self.boot_rom.len());
        for b in self.boot_rom.iter_mut() {
            *b = 0xFF;
        }
        self.boot_rom[..size].copy_from_slice(&buffer[..size]);
    }

    /// GB_load_rom_from_buffer
    pub fn load_rom(&mut self, buffer: &[u8]) -> Result<(), String> {
        let size = rounded_rom_size(buffer.len());
        self.rom_size = size as u32;
        self.rom = vec![0xFF; size];
        self.rom[..buffer.len()].copy_from_slice(buffer);
        self.configure_cart()
    }

    /// GB_run
    pub fn run(&mut self) -> u32 {
        self.vblank_just_occured = false;
        self.cycles_since_run = 0;
        self.cpu_run();
        if self.s.io[IO_IF] & 0x10 == 0 && (self.s.io[IO_JOYP] & 0x30) != 0x30 {
            self.joyp_accessed = true;
        }
        self.cycles_since_run
    }
}
