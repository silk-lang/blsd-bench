//! Cartridge table and bank mapping (mbc.c): ROM only, MBC1 (with MBC1M
//! multicart detection), MBC2, MBC3 (no RTC) and MBC5.

use crate::gb::{Gb, MbcState};

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub enum MbcType {
    NoMbc,
    Mbc1,
    Mbc2,
    Mbc3,
    Mbc5,
    Mbc7,
    Mmm01,
    Huc1,
    Huc3,
    Camera,
}

#[derive(Clone, Copy, PartialEq, Eq, Debug)]
pub struct CartType {
    pub mbc_type: MbcType,
    pub has_ram: bool,
    pub has_battery: bool,
    pub has_rtc: bool,
    pub has_rumble: bool,
}

const fn cart(mbc_type: MbcType, has_ram: bool, has_battery: bool, has_rtc: bool, has_rumble: bool) -> CartType {
    CartType { mbc_type, has_ram, has_battery, has_rtc, has_rumble }
}

const NONE: CartType = cart(MbcType::NoMbc, false, false, false, false);

/// GB_cart_defs
pub const CART_DEFS: [CartType; 256] = {
    use MbcType::*;
    let mut t = [NONE; 256];
    t[0x00] = cart(NoMbc, false, false, false, false);
    t[0x01] = cart(Mbc1, false, false, false, false);
    t[0x02] = cart(Mbc1, true, false, false, false);
    t[0x03] = cart(Mbc1, true, true, false, false);
    t[0x05] = cart(Mbc2, true, false, false, false);
    t[0x06] = cart(Mbc2, true, true, false, false);
    t[0x08] = cart(NoMbc, true, false, false, false);
    t[0x09] = cart(NoMbc, true, true, false, false);
    t[0x0B] = cart(Mmm01, false, false, false, false);
    t[0x0C] = cart(Mmm01, true, false, false, false);
    t[0x0D] = cart(Mmm01, true, true, false, false);
    t[0x0F] = cart(Mbc3, false, true, true, false);
    t[0x10] = cart(Mbc3, true, true, true, false);
    t[0x11] = cart(Mbc3, false, false, false, false);
    t[0x12] = cart(Mbc3, true, false, false, false);
    t[0x13] = cart(Mbc3, true, true, false, false);
    t[0x19] = cart(Mbc5, false, false, false, false);
    t[0x1A] = cart(Mbc5, true, false, false, false);
    t[0x1B] = cart(Mbc5, true, true, false, false);
    t[0x1C] = cart(Mbc5, false, false, false, true);
    t[0x1D] = cart(Mbc5, true, false, false, true);
    t[0x1E] = cart(Mbc5, true, true, false, true);
    t[0x22] = cart(Mbc7, true, true, false, false);
    t[0xFC] = cart(Camera, true, true, false, false);
    t[0xFD] = cart(NoMbc, false, false, false, false);
    t[0xFE] = cart(Huc3, true, true, true, false);
    t[0xFF] = cart(Huc1, true, true, false, false);
    t
};

impl Gb {
    /// GB_update_mbc_mappings
    pub fn update_mbc_mappings(&mut self) {
        let m = &mut self.mbc;
        match self.cart.mbc_type {
            MbcType::NoMbc => {}
            MbcType::Mbc1 => {
                if !self.mbc1_wiring_mbc1m {
                    m.mbc_rom_bank = m.mbc1_bank_low as u16 | ((m.mbc1_bank_high as u16) << 5);
                    if m.mbc1_mode == 0 {
                        m.mbc_ram_bank = 0;
                        m.mbc_rom0_bank = 0;
                    } else {
                        m.mbc_ram_bank = m.mbc1_bank_high;
                        m.mbc_rom0_bank = (m.mbc1_bank_high as u16) << 5;
                    }
                    if (m.mbc_rom_bank & 0x1F) == 0 {
                        m.mbc_rom_bank = m.mbc_rom_bank.wrapping_add(1);
                    }
                } else {
                    m.mbc_rom_bank = (m.mbc1_bank_low & 0xF) as u16 | ((m.mbc1_bank_high as u16) << 4);
                    if m.mbc1_mode == 0 {
                        m.mbc_ram_bank = 0;
                        m.mbc_rom0_bank = 0;
                    } else {
                        m.mbc_rom0_bank = (m.mbc1_bank_high as u16) << 4;
                        m.mbc_ram_bank = 0;
                    }
                    if (m.mbc1_bank_low & 0x1F) == 0 {
                        m.mbc_rom_bank = m.mbc_rom_bank.wrapping_add(1);
                    }
                }
            }
            MbcType::Mbc2 => {
                m.mbc_rom_bank = m.mbc2_rom_bank as u16;
                if (m.mbc_rom_bank & 0xF) == 0 {
                    m.mbc_rom_bank = 1;
                }
            }
            MbcType::Mbc3 => {
                m.mbc_rom_bank = m.mbc3_rom_bank as u16;
                m.mbc_ram_bank = m.mbc3_ram_bank;
                if !self.is_mbc30 {
                    m.mbc_rom_bank &= 0x7F;
                }
                if m.mbc_rom_bank == 0 {
                    m.mbc_rom_bank = 1;
                }
            }
            MbcType::Mbc5 => {
                m.mbc_rom_bank = m.mbc5_rom_bank_low as u16 | ((m.mbc5_rom_bank_high as u16) << 8);
                m.mbc_ram_bank = m.mbc5_ram_bank;
            }
            _ => unreachable!(),
        }
    }

    /// GB_configure_cart
    pub fn configure_cart(&mut self) -> Result<(), String> {
        self.mbc = MbcState::default();
        let mut cart_index = self.rom[0x147] as usize;
        self.cart = CART_DEFS[cart_index];
        let rom_size = self.rom_size as usize;
        if self.cart.mbc_type == MbcType::Mmm01 {
            return Err("unsupported cartridge type (MMM01)".into());
        } else if rom_size > 0x8000 {
            let maybe_mmm01_type = CART_DEFS[self.rom[rom_size - 0x8000 + 0x147] as usize];
            if self.rom[0x104..0x134] == self.rom[rom_size - 0x8000 + 0x104..rom_size - 0x8000 + 0x134] {
                if maybe_mmm01_type.mbc_type == MbcType::Mmm01
                    || self.rom[rom_size - 0x8000 + 0x147] == 0x11
                {
                    return Err("unsupported cartridge type (MMM01)".into());
                }
            }
        }

        if self.rom[0x147] == 0xBC && self.rom[0x149] == 0xC1 && self.rom[0x14A] == 0x65 {
            return Err("unsupported cartridge type (TPP1)".into());
        }

        if self.rom[0x147] == 0 && rom_size > 0x8000 {
            cart_index = 0x11;
            self.cart = CART_DEFS[cart_index];
        }

        if !self.cart.has_ram && self.cart.mbc_type != MbcType::NoMbc && self.rom[0x149] != 0 {
            /* cartridge_type++ */
            cart_index += 1;
            self.cart = CART_DEFS[cart_index];
        }

        match self.cart.mbc_type {
            MbcType::NoMbc | MbcType::Mbc1 | MbcType::Mbc2 | MbcType::Mbc3 | MbcType::Mbc5 => {}
            other => return Err(format!("unsupported cartridge type ({:?})", other)),
        }
        if self.cart.has_rtc {
            return Err("unsupported cartridge type (RTC)".into());
        }

        let old_mbc_ram_size = self.mbc_ram.len() as u32;
        self.mbc.mbc_ram_size = 0;

        if self.cart.has_ram {
            if self.cart.mbc_type == MbcType::Mbc2 {
                self.mbc.mbc_ram_size = 0x200;
            } else {
                const RAM_SIZES: [u32; 6] = [0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000];
                let idx = self.rom[0x149] as usize;
                self.mbc.mbc_ram_size = if idx < RAM_SIZES.len() { RAM_SIZES[idx] } else { 0 };
            }

            if !self.mbc_ram.is_empty() && old_mbc_ram_size != self.mbc.mbc_ram_size {
                self.mbc_ram = Vec::new();
            }

            if self.mbc.mbc_ram_size != 0 && self.mbc_ram.is_empty() {
                self.mbc_ram = vec![0xFF; self.mbc.mbc_ram_size as usize];
            }
        }

        if self.cart.mbc_type == MbcType::Mbc1 {
            if rom_size >= 0x44000 && self.rom[0x104..0x134] == self.rom[0x40104..0x40134] {
                self.mbc1_wiring_mbc1m = true;
            }
        }

        if self.cart.mbc_type == MbcType::Mbc3 {
            if rom_size > 0x200000 || self.mbc.mbc_ram_size > 0x8000 {
                self.is_mbc30 = true;
            }
        }

        self.reset_mbc();
        Ok(())
    }

    /// GB_reset_mbc
    pub fn reset_mbc(&mut self) {
        self.mbc.mbc_rom0_bank = 0;
        if self.cart.mbc_type == MbcType::Mbc5 {
            self.mbc.mbc5_rom_bank_low = 1;
            self.mbc.mbc_rom_bank = 1;
        } else {
            self.mbc.mbc_rom_bank = 1;
        }
    }

    /// write_mbc
    pub fn write_mbc(&mut self, addr: u16, value: u8) {
        let m = &mut self.mbc;
        match self.cart.mbc_type {
            MbcType::NoMbc => return,
            MbcType::Mbc1 => match addr & 0xF000 {
                0x0000 | 0x1000 => m.mbc_ram_enable = (value & 0xF) == 0xA,
                0x2000 | 0x3000 => m.mbc1_bank_low = value & 0x1F,
                0x4000 | 0x5000 => m.mbc1_bank_high = value & 0x3,
                0x6000 | 0x7000 => m.mbc1_mode = value & 1,
                _ => {}
            },
            MbcType::Mbc2 => match addr & 0x4100 {
                0x0000 => m.mbc_ram_enable = (value & 0xF) == 0xA,
                0x0100 => m.mbc2_rom_bank = value & 0xF,
                _ => {}
            },
            MbcType::Mbc3 => match addr & 0xF000 {
                0x0000 | 0x1000 => m.mbc_ram_enable = (value & 0xF) == 0xA,
                0x2000 | 0x3000 => m.mbc3_rom_bank = value,
                0x4000 | 0x5000 => {
                    m.mbc3_ram_bank = value & 7;
                    /* rtc_mapped only matters for RTC carts, which are unsupported */
                }
                _ => {} /* RTC latch */
            },
            MbcType::Mbc5 => match addr & 0xF000 {
                0x0000 | 0x1000 => m.mbc_ram_enable = value == 0x0A,
                0x2000 => m.mbc5_rom_bank_low = value,
                0x3000 => m.mbc5_rom_bank_high = value & 1,
                0x4000 | 0x5000 => {
                    let mut value = value;
                    if self.cart.has_rumble {
                        if (value & 8 != 0) != (m.rumble_strength != 0) {
                            m.rumble_strength = if m.rumble_strength != 0 { 0 } else { 3 };
                        }
                        value &= 7;
                    }
                    m.mbc5_ram_bank = value & 0xF;
                }
                _ => {}
            },
            _ => unreachable!(),
        }
        self.update_mbc_mappings();
    }
}
