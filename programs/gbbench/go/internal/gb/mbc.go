package gb

import "bytes"

// MBC types (GB_cartridge_t.mbc_type).
const (
	noMbc = iota
	mbc1
	mbc2
	mbc3
	mbc5
	mbc7
	mbcMMM01
	mbcHuC1
	mbcHuC3
	mbcTPP1
	mbcCamera
)

const (
	standardMbc1Wiring = 0
	mbc1MWiring        = 1
)

type cartridge struct {
	mbcType    int
	hasRAM     bool
	hasBattery bool
	hasRTC     bool
	hasRumble  bool
}

// cartDefs is GB_cart_defs.
var cartDefs = [256]cartridge{
	0x00: {noMbc, false, false, false, false},
	0x01: {mbc1, false, false, false, false},
	0x02: {mbc1, true, false, false, false},
	0x03: {mbc1, true, true, false, false},
	0x05: {mbc2, true, false, false, false},
	0x06: {mbc2, true, true, false, false},
	0x08: {noMbc, true, false, false, false},
	0x09: {noMbc, true, true, false, false},
	0x0B: {mbcMMM01, false, false, false, false},
	0x0C: {mbcMMM01, true, false, false, false},
	0x0D: {mbcMMM01, true, true, false, false},
	0x0F: {mbc3, false, true, true, false},
	0x10: {mbc3, true, true, true, false},
	0x11: {mbc3, false, false, false, false},
	0x12: {mbc3, true, false, false, false},
	0x13: {mbc3, true, true, false, false},
	0x19: {mbc5, false, false, false, false},
	0x1A: {mbc5, true, false, false, false},
	0x1B: {mbc5, true, true, false, false},
	0x1C: {mbc5, false, false, false, true},
	0x1D: {mbc5, true, false, false, true},
	0x1E: {mbc5, true, true, false, true},
	0x22: {mbc7, true, true, false, false},
	0xFC: {mbcCamera, true, true, false, false},
	0xFD: {noMbc, false, false, false, false},
	0xFE: {mbcHuC3, true, true, true, false},
	0xFF: {mbcHuC1, true, true, false, false},
}

// cartIndex returns the index of gb.cart in cartDefs.
func (gb *GB) cartIndex() int {
	for i := range cartDefs {
		if &cartDefs[i] == gb.cart {
			return i
		}
	}
	return 0
}

// updateMbcMappings is GB_update_mbc_mappings for the supported MBCs.
func (gb *GB) updateMbcMappings() {
	switch gb.cart.mbcType {
	case noMbc:
		return
	case mbc1:
		switch gb.mbc1Wiring {
		case standardMbc1Wiring:
			gb.mbcRomBank = uint16(gb.mbc1BankLow) | uint16(gb.mbc1BankHigh)<<5
			if gb.mbc1Mode == 0 {
				gb.mbcRamBank = 0
				gb.mbcRom0Bank = 0
			} else {
				gb.mbcRamBank = gb.mbc1BankHigh
				gb.mbcRom0Bank = uint16(gb.mbc1BankHigh) << 5
			}
			if gb.mbcRomBank&0x1F == 0 {
				gb.mbcRomBank++
			}
		case mbc1MWiring:
			gb.mbcRomBank = uint16(gb.mbc1BankLow&0xF) | uint16(gb.mbc1BankHigh)<<4
			if gb.mbc1Mode == 0 {
				gb.mbcRamBank = 0
				gb.mbcRom0Bank = 0
			} else {
				gb.mbcRom0Bank = uint16(gb.mbc1BankHigh) << 4
				gb.mbcRamBank = 0
			}
			if gb.mbc1BankLow&0x1F == 0 {
				gb.mbcRomBank++
			}
		}
	case mbc2:
		gb.mbcRomBank = uint16(gb.mbc2RomBank)
		if gb.mbcRomBank&0xF == 0 {
			gb.mbcRomBank = 1
		}
	case mbc3:
		gb.mbcRomBank = uint16(gb.mbc3RomBank)
		gb.mbcRamBank = gb.mbc3RamBank
		if !gb.isMbc30 {
			gb.mbcRomBank &= 0x7F
		}
		if gb.mbcRomBank == 0 {
			gb.mbcRomBank = 1
		}
	case mbc5:
		gb.mbcRomBank = uint16(gb.mbc5RomBankLow) | uint16(gb.mbc5RomBankHigh)<<8
		gb.mbcRamBank = gb.mbc5RamBank
	default:
		panic("unsupported MBC")
	}
}

func (gb *GB) clearMbcSection() {
	gb.mbcRomBank = 0
	gb.mbcRom0Bank = 0
	gb.mbcRamBank = 0
	gb.mbcRamSize = 0
	gb.mbcRamEnable = false
	gb.mbc1BankLow, gb.mbc1BankHigh, gb.mbc1Mode = 0, 0, 0
	gb.mbc2RomBank = 0
	gb.mbc3RomBank, gb.mbc3RamBank, gb.mbc3RtcMapped = 0, 0, false
	gb.mbc5RomBankLow, gb.mbc5RomBankHigh, gb.mbc5RamBank = 0, 0, 0
	gb.rumbleStrength = 0
	gb.cartIr = false
}

var ramSizes = [256]uint32{0, 0x800, 0x2000, 0x8000, 0x20000, 0x10000}

// configureCart is GB_configure_cart. MMM01, TPP1, MBC7, HuC and camera
// cartridges are outside this port's scope and are reported as errors.
func (gb *GB) configureCart() error {
	gb.clearMbcSection()
	gb.cart = &cartDefs[gb.rom[0x147]]
	if gb.cart.mbcType == mbcMMM01 {
		return errUnsupportedCart
	} else if gb.romSize > 0x8000 {
		maybe := &cartDefs[gb.rom[gb.romSize-0x8000+0x147]]
		if bytes.Equal(gb.rom[0x104:0x134], gb.rom[gb.romSize-0x8000+0x104:gb.romSize-0x8000+0x134]) {
			if maybe.mbcType == mbcMMM01 || gb.rom[gb.romSize-0x8000+0x147] == 0x11 {
				return errUnsupportedCart
			}
		}
	}
	if gb.rom[0x147] == 0xBC && gb.rom[0x149] == 0xC1 && gb.rom[0x14A] == 0x65 {
		return errUnsupportedCart
	}
	if gb.rom[0x147] == 0 && gb.romSize > 0x8000 {
		gb.cart = &cartDefs[0x11]
	}
	if !gb.cart.hasRAM && gb.cart.mbcType != noMbc && gb.rom[0x149] != 0 {
		gb.cart = &cartDefs[gb.cartIndex()+1]
	}
	switch gb.cart.mbcType {
	case noMbc, mbc1, mbc2, mbc3, mbc5:
	default:
		return errUnsupportedCart
	}

	oldMbcRamSize := gb.mbcRamSize
	gb.mbcRamSize = 0
	if gb.cart.hasRAM {
		if gb.cart.mbcType == mbc2 {
			gb.mbcRamSize = 0x200
		} else {
			gb.mbcRamSize = ramSizes[gb.rom[0x149]]
		}
		if gb.mbcRam != nil && oldMbcRamSize != gb.mbcRamSize {
			gb.mbcRam = nil
		}
		if gb.mbcRamSize != 0 && gb.mbcRam == nil {
			gb.mbcRam = make([]byte, gb.mbcRamSize)
			for i := range gb.mbcRam {
				gb.mbcRam[i] = 0xFF
			}
		}
	}

	if gb.cart.mbcType == mbc1 {
		if gb.romSize >= 0x44000 && bytes.Equal(gb.rom[0x104:0x134], gb.rom[0x40104:0x40134]) {
			gb.mbc1Wiring = mbc1MWiring
		}
	}
	if gb.cart.mbcType == mbc3 {
		if gb.romSize > 0x200000 || gb.mbcRamSize > 0x8000 {
			gb.isMbc30 = true
		}
	}
	gb.resetMBC()
	return nil
}

// resetMBC is GB_reset_mbc.
func (gb *GB) resetMBC() {
	gb.mbcRom0Bank = 0
	if gb.cart.mbcType == mbc5 {
		gb.mbc5RomBankLow = 1
		gb.mbcRomBank = 1
	} else {
		gb.mbcRomBank = 1
	}
}
