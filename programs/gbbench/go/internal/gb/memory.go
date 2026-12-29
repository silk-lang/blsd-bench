package gb

// Translation of memory.c.

const (
	busMain = iota
	busRAM
	busVRAM
)

func (gb *GB) busForAddr(addr uint16) int {
	if addr < 0x8000 {
		return busMain
	}
	if addr < 0xA000 {
		return busVRAM
	}
	if addr < 0xC000 {
		return busMain
	}
	if gb.isCGB {
		return busRAM
	}
	return busMain
}

func bitwiseGlitch(a, b, c uint16) uint16 {
	return ((a ^ c) & (b ^ c)) ^ c
}

func bitwiseGlitchRead(a, b, c uint16) uint16 {
	return b | (a & c)
}

func bitwiseGlitchReadSecondary(a, b, c, d uint16) uint16 {
	return (b & (a | c | d)) | (a & c & d)
}

func bitwiseGlitchTertiaryRead1(a, b, c, d, e uint16) uint16 {
	return c | (a & b & d & e)
}

func bitwiseGlitchTertiaryRead2(a, b, c, d, e uint16) uint16 {
	return (c & (a | b | d | e)) | (a & b & d & e)
}

func bitwiseGlitchTertiaryRead3(a, b, c, d, e uint16) uint16 {
	return (c & (a | b | d | e)) | (b & d & e)
}

func bitwiseGlitchQuaternaryReadDMG(a, b, c, d, e, f, g, h uint16) uint16 {
	return (e & (h | g | (^d & f) | c | b)) | (c & g & h)
}

// oamWord reads the little-endian 16-bit word at byte offset off of OAM.
// oamAt mirrors SameBoy's OAM-bug pointer arithmetic, which can run past the
// end of oam[] into the struct fields that follow it in GB_gameboy_t.
func (gb *GB) oamAt(i int) *uint8 {
	if i < 0xA0 {
		return &gb.oam[i]
	}
	if i < 0xE0 {
		return &gb.bgPalData[i-0xA0]
	}
	return &gb.objPalData[i-0xE0]
}

func (gb *GB) oamWord(off int) uint16 {
	return uint16(*gb.oamAt(off)) | uint16(*gb.oamAt(off + 1))<<8
}

func (gb *GB) setOamWord(off int, v uint16) {
	*gb.oamAt(off) = uint8(v)
	*gb.oamAt(off + 1) = uint8(v >> 8)
}

func (gb *GB) triggerOamBug(address uint16) {
	if gb.isCGB {
		return
	}

	if address >= 0xFE00 && address < 0xFF00 {
		gb.displaySync()
		if gb.accessedOamRow != 0xFF && gb.accessedOamRow >= 8 {
			base := int(gb.accessedOamRow)
			gb.setOamWord(base, bitwiseGlitch(gb.oamWord(base), gb.oamWord(base-8), gb.oamWord(base-4)))
			for i := 2; i < 8; i++ {
				*gb.oamAt(base + i) = *gb.oamAt(base - 8 + i)
			}
		}
	}
}

func (gb *GB) oamBugSecondaryReadCorruption() {
	if gb.accessedOamRow < 0x98 {
		base := int(gb.accessedOamRow)
		gb.setOamWord(base-8, bitwiseGlitchReadSecondary(gb.oamWord(base-16), gb.oamWord(base-8), gb.oamWord(base), gb.oamWord(base-4)))
		for i := 0; i < 8; i++ {
			*gb.oamAt(base - 0x10 + i) = *gb.oamAt(base - 0x08 + i)
		}
	}
}

func (gb *GB) oamBugQuaternaryReadCorruption() {
	if gb.accessedOamRow < 0x98 {
		base := int(gb.accessedOamRow)
		gb.setOamWord(base-8, bitwiseGlitchQuaternaryReadDMG(gb.oamWord(0),
			gb.oamWord(base),
			gb.oamWord(base-4),
			gb.oamWord(base-6),
			gb.oamWord(base-8),
			gb.oamWord(base-14),
			gb.oamWord(base-16),
			gb.oamWord(base-32)))
		for i := 0; i < 8; i++ {
			v := *gb.oamAt(base - 0x08 + i)
			*gb.oamAt(base - 0x20 + i) = v
			*gb.oamAt(base - 0x10 + i) = v
		}
	}
}

func (gb *GB) oamBugTertiaryReadCorruption(op func(a, b, c, d, e uint16) uint16) {
	if gb.accessedOamRow < 0x98 {
		base := int(gb.accessedOamRow)
		gb.setOamWord(base-8, op(gb.oamWord(base),
			gb.oamWord(base-4),
			gb.oamWord(base-8),
			gb.oamWord(base-16),
			gb.oamWord(base-32)))
		for i := 0; i < 8; i++ {
			v := *gb.oamAt(base - 0x08 + i)
			*gb.oamAt(base - 0x20 + i) = v
			*gb.oamAt(base - 0x10 + i) = v
		}
	}
}

func (gb *GB) triggerOamBugRead(address uint16) {
	if gb.isCGB {
		return
	}

	if address >= 0xFE00 && address < 0xFF00 {
		if gb.accessedOamRow != 0xFF && gb.accessedOamRow >= 8 {
			if gb.accessedOamRow&0x18 == 0x10 {
				gb.oamBugSecondaryReadCorruption()
			} else if gb.accessedOamRow&0x18 == 0x00 {
				if gb.accessedOamRow == 0x40 {
					gb.oamBugQuaternaryReadCorruption()
				} else {
					if gb.accessedOamRow == 0x20 {
						gb.oamBugTertiaryReadCorruption(bitwiseGlitchTertiaryRead2)
					} else if gb.accessedOamRow == 0x60 {
						gb.oamBugTertiaryReadCorruption(bitwiseGlitchTertiaryRead3)
					} else {
						gb.oamBugTertiaryReadCorruption(bitwiseGlitchTertiaryRead1)
					}
				}
			} else {
				base := int(gb.accessedOamRow)
				v := bitwiseGlitchRead(gb.oamWord(base), gb.oamWord(base-8), gb.oamWord(base-4))
				gb.setOamWord(base, v)
				gb.setOamWord(base-8, v)
			}
			for i := 0; i < 8; i++ {
				*gb.oamAt(int(gb.accessedOamRow) + i) = *gb.oamAt(int(gb.accessedOamRow) - 8 + i)
			}
			if gb.accessedOamRow == 0x80 {
				copy(gb.oam[0:8], gb.oam[gb.accessedOamRow:int(gb.accessedOamRow)+8])
			}
		}
	}
}

func (gb *GB) isAddrInDmaUse(addr uint16) bool {
	if !gb.isDmaActive() || addr >= 0xFE00 || gb.hdmaInProgress {
		return false
	}
	if gb.dmaCurrentDest == 0xFF || gb.dmaCurrentDest == 0x0 {
		return false
	}
	if addr >= 0xFE00 {
		return false
	}
	if gb.dmaCurrentSrc == addr {
		return false
	}
	if gb.dmaCurrentSrc >= 0xE000 && gb.dmaCurrentSrc&^0x2000 == addr {
		return false
	}
	if gb.isCGB {
		if addr >= 0xC000 {
			return gb.busForAddr(gb.dmaCurrentSrc) != busVRAM
		}
		if gb.dmaCurrentSrc >= 0xE000 {
			return gb.busForAddr(addr) != busVRAM
		}
	}
	return gb.busForAddr(addr) == gb.busForAddr(gb.dmaCurrentSrc)
}

func (gb *GB) readROM(addr uint16) uint8 {
	if addr < 0x100 && !gb.bootRomFinished {
		return gb.bootRom[addr]
	}

	if addr >= 0x200 && addr < 0x900 && gb.isCGB && !gb.bootRomFinished {
		return gb.bootRom[addr]
	}

	if gb.romSize == 0 {
		return 0xFF
	}
	effectiveAddress := uint32(addr&0x3FFF) + uint32(gb.mbcRom0Bank)*0x4000
	return gb.rom[effectiveAddress&(gb.romSize-1)]
}

func (gb *GB) readMbcROM(addr uint16) uint8 {
	effectiveAddress := uint32(addr&0x3FFF) + uint32(gb.mbcRomBank)*0x4000
	return gb.rom[effectiveAddress&(gb.romSize-1)]
}

func (gb *GB) vramBankOffset() int {
	if gb.cgbVramBank {
		return 0x2000
	}
	return 0
}

func (gb *GB) readVRAM(addr uint16) uint8 {
	if !gb.isDmaActive() {
		gb.displaySync()
	} else {
		if uint16(gb.dmaCurrentDest)&0xE000 == 0x8000 { // always false, as in SameBoy (uint8 field)
			gb.cpuVramBus = gb.vram[int(addr&0x1FFF)+gb.vramBankOffset()]
			return gb.cpuVramBus
		}
	}

	if gb.vramReadBlocked && !gb.inDmaRead {
		return 0xFF
	}
	if gb.displayState == 22 {
		if !gb.isCGB {
			if addr&0x1000 != 0 && gb.lastTileDataAddress&0x1000 == 0 {
				addr &^= 0x1000
			}
		} else if !gb.cgbDoubleSpeed {
			if addr&0x1000 != 0 {
				if gb.model <= modelCGBC && gb.lastTileDataAddress&0x1000 == 0 {
					return 0
				}
				addr = gb.lastTileIndexAddress
			} else if gb.lastTileDataAddress&0x1000 != 0 {
				if gb.model >= ModelCGBE {
					ret := gb.cpuVramBus
					gb.cpuVramBus = gb.vram[int(addr&0x1FFF)+gb.vramBankOffset()]
					return ret
				}
				return gb.cpuVramBus
			} else {
				addr = gb.lastTileDataAddress
			}
		}
	}
	gb.cpuVramBus = gb.vram[int(addr&0x1FFF)+gb.vramBankOffset()]
	return gb.cpuVramBus
}

func (gb *GB) readMbcRAM(addr uint16) uint8 {
	if !gb.mbcRamEnable {
		gb.returnedOpenBus = true
		return gb.dataBus
	}

	if gb.cart.hasRTC && gb.mbc3RtcMapped {
		// RTC registers are not part of this port (no fixture uses an RTC).
		gb.returnedOpenBus = true
		return gb.dataBus
	}

	if gb.mbcRam == nil || gb.mbcRamSize == 0 {
		gb.returnedOpenBus = true
		return gb.dataBus
	}

	effectiveBank := gb.mbcRamBank
	if gb.cart.mbcType == mbc3 && !gb.isMbc30 {
		if gb.cart.hasRTC {
			if effectiveBank > 3 {
				return 0xFF
			}
		}
		effectiveBank &= 0x3
	}
	ret := gb.mbcRam[(uint32(addr&0x1FFF)+uint32(effectiveBank)*0x2000)&(gb.mbcRamSize-1)]
	if gb.cart.mbcType == mbc2 {
		ret |= 0xF0
	}
	return ret
}

func (gb *GB) readRAM(addr uint16) uint8 {
	return gb.ram[addr&0x0FFF]
}

func (gb *GB) readBankedRAM(addr uint16) uint8 {
	return gb.ram[int(addr&0x0FFF)+int(gb.cgbRamBank)*0x1000]
}

func (gb *GB) syncPpuIfNeeded(registerAccessed uint8) {
	switch registerAccessed {
	case ioIF, ioLCDC, ioSTAT, ioSCY, ioSCX, ioLY, ioLYC, ioDMA, ioBGP, ioOBP0, ioOBP1,
		ioWY, ioWX, ioHDMA1, ioHDMA2, ioHDMA3, ioHDMA4, ioHDMA5, ioBGPI, ioBGPD, ioOBPI,
		ioOBPD, ioOPRI:
		gb.displaySync()
	}
}

func (gb *GB) readOAM(addr uint8) uint8 {
	if addr < 0xA0 {
		return gb.oam[addr]
	}

	switch gb.model {
	case ModelCGBE:
		return (addr & 0xF0) | (addr >> 4)
	default: // DMG-B
		return 0
	}
}

func (gb *GB) readHighMemory(addr uint16) uint8 {
	if addr < 0xFE00 {
		return gb.readBankedRAM(addr)
	}

	if addr < 0xFF00 {
		gb.displaySync()
		if gb.oamWriteBlocked && !gb.isCGB {
			if !gb.disableOamCorruption {
				gb.triggerOamBugRead(addr)
			}
			return 0xFF
		}

		if gb.isDmaActive() && (gb.dmaCurrentDest != 0 || gb.dmaRestarting) {
			return 0xFF
		}

		if gb.oamReadBlocked {
			if !gb.isCGB && !gb.disableOamCorruption {
				if addr < 0xFEA0 {
					if gb.accessedOamRow == 0 {
						w := int(addr & 0xF8)
						v := bitwiseGlitchRead(gb.oamWord(0), gb.oamWord(w), gb.oamWord(int(addr&0xFF)&^1))
						gb.setOamWord(w, v)
						gb.setOamWord(0, v)

						for i := 2; i < 8; i++ {
							gb.oam[i] = gb.oam[int(addr&0xF8)+i]
						}
					} else if gb.accessedOamRow == 0xA0 {
						target := int(addr&7) | 0x98
						a := gb.oamWord(0x9C)
						b := gb.oamWord(target &^ 1)
						c := gb.oamWord(int(addr & 0xF8))
						switch addr & 7 {
						case 0, 1:
							if gb.model&modelFamilyMask == modelDMGFamily {
								gb.setOamWord(target&^1, (a&b)|(a&c)|(b&c))
							} else {
								gb.setOamWord(target&^1, bitwiseGlitchRead(a, b, c))
							}
						case 2, 3:
							c = gb.oamWord(int(addr & 0xFE))
							gb.setOamWord(target&^1, (a&b)|(a&c)|(b&c))
						case 4, 5:
						case 6, 7:
							gb.setOamWord(target&^1, bitwiseGlitchRead(a, b, c))
						}

						for i := 0; i < 8; i++ {
							gb.oam[int(addr&0xF8)+i] = gb.oam[0x98+i]
						}
					}
				}
			}
			return 0xFF
		}

		return gb.readOAM(uint8(addr))
	}

	if addr < 0xFF80 {
		gb.syncPpuIfNeeded(uint8(addr))
		switch uint8(addr) {
		case ioIF:
			return gb.io[ioIF] | 0xE0
		case ioTAC:
			return gb.io[ioTAC] | 0xF8
		case ioSTAT:
			return gb.io[ioSTAT] | 0x80
		case ioOPRI:
			if !gb.isCGB {
				return 0xFF
			}
			return gb.io[ioOPRI] | 0xFE

		case ioPCM12:
			if !gb.isCGB {
				return 0xFF
			}
			gb.apuRun(true)
			var v uint8
			if gb.apu.isActive[chSquare2] {
				v = gb.apu.samples[chSquare2] << 4
			}
			if gb.apu.isActive[chSquare1] {
				v |= gb.apu.samples[chSquare1]
			}
			if gb.model <= modelCGBC {
				v &= gb.apu.pcmMask[0]
			}
			return v
		case ioPCM34:
			if !gb.isCGB {
				return 0xFF
			}
			gb.apuRun(true)
			var v uint8
			if gb.apu.isActive[chNoise] {
				v = gb.apu.samples[chNoise] << 4
			}
			if gb.apu.isActive[chWave] {
				v |= gb.apu.samples[chWave]
			}
			if gb.model <= modelCGBC {
				v &= gb.apu.pcmMask[1]
			}
			return v
		case ioJOYP:
			gb.joypAccessed = true
			gb.timingSync()
			if gb.joypSwitchingDelay != 0 {
				return (gb.io[ioJOYP] &^ 0x30) | (gb.joypSwitchValue & 0x30)
			}
			return gb.io[ioJOYP]
		case ioTMA, ioLCDC, ioSCY, ioSCX, ioLY, ioLYC, ioBGP, ioOBP0, ioOBP1, ioWY, ioWX, ioSC, ioSB, ioDMA:
			return gb.io[uint8(addr)]
		case ioTIMA:
			if gb.timaReloadState == timaReloading {
				return 0
			}
			return gb.io[ioTIMA]
		case ioDIV:
			return uint8(gb.divCounter >> 8)
		case ioHDMA5:
			if !gb.cgbMode {
				return 0xFF
			}
			var v uint8 = 0x80
			if gb.hdmaOn || gb.hdmaOnHblank {
				v = 0
			}
			return v | ((gb.hdmaStepsLeft - 1) & 0x7F)
		case ioSVBK:
			if !gb.cgbMode {
				return 0xFF
			}
			return gb.io[ioSVBK]
		case ioVBK:
			if !gb.isCGB {
				return 0xFF
			}
			return b2u8(gb.cgbVramBank) | ^uint8(0x1)

		case ioBGPI, ioOBPI:
			if !gb.isCGB {
				return 0xFF
			}
			return gb.io[uint8(addr)] | 0x40

		case ioBGPD, ioOBPD:
			if !gb.cgbMode && gb.bootRomFinished {
				return 0xFF
			}
			if gb.cgbPalettesBlocked {
				return 0xFF
			}
			indexReg := uint8(addr) - 1
			if uint8(addr) == ioBGPD {
				return gb.bgPalData[gb.io[indexReg]&0x3F]
			}
			return gb.objPalData[gb.io[indexReg]&0x3F]

		case ioKEY1:
			if !gb.cgbMode {
				return 0xFF
			}
			if gb.cgbDoubleSpeed {
				return (gb.io[ioKEY1] & 0x7F) | 0xFE
			}
			return (gb.io[ioKEY1] & 0x7F) | 0x7E
		case ioBANK:
			return 0xFE | b2u8(gb.bootRomFinished)
		case ioRP:
			if !gb.cgbMode {
				return 0xFF
			}
			ret := (gb.io[ioRP] & 0xC1) | 0x2E
			if gb.model != ModelCGBE {
				ret |= 0x10
			}
			if (gb.io[ioRP]&0xC0 == 0xC0 && gb.effectiveIrInput) && gb.model <= ModelCGBE {
				ret &^= 2
			}
			return ret
		case ioPSWX, ioPSWY:
			if gb.isCGB {
				return gb.io[uint8(addr)]
			}
			return 0xFF
		case ioPSW:
			if gb.cgbMode {
				return gb.io[uint8(addr)]
			}
			return 0xFF
		case ioPGB:
			if gb.isCGB {
				return gb.io[uint8(addr)] | 0x8F
			}
			return 0xFF
		default:
			if uint8(addr) >= ioNR10 && uint8(addr) <= ioWavEnd {
				return gb.apuRead(uint8(addr))
			}
			return 0xFF
		}
	}

	if addr == 0xFFFF {
		return gb.interruptEnable
	}

	return gb.hram[addr-0xFF80]
}

func (gb *GB) readMap(addr uint16) uint8 {
	switch addr >> 12 {
	case 0, 1, 2, 3:
		return gb.readROM(addr)
	case 4, 5, 6, 7:
		return gb.readMbcROM(addr)
	case 8, 9:
		return gb.readVRAM(addr)
	case 0xA, 0xB:
		return gb.readMbcRAM(addr)
	case 0xC, 0xE:
		return gb.readRAM(addr)
	case 0xD:
		return gb.readBankedRAM(addr)
	default:
		return gb.readHighMemory(addr)
	}
}

// readMemory is GB_read_memory.
func (gb *GB) readMemory(addr uint16) uint8 {
	if gb.isAddrInDmaUse(addr) {
		if gb.isCGB && gb.busForAddr(addr) == busMain && gb.dmaCurrentSrc >= 0xE000 {
			return 0xFF
		}

		if gb.isCGB && gb.busForAddr(gb.dmaCurrentSrc) != busRAM && addr >= 0xC000 {
			addr = ((gb.dmaCurrentSrc - 1) & 0x1000) | (addr & 0xFFF) | 0xC000
		} else if gb.isCGB && gb.dmaCurrentSrc >= 0xE000 && addr >= 0xC000 {
			addr = ((gb.dmaCurrentSrc - 1) & 0x1000) | (addr & 0xFFF) | 0xC000
		} else {
			addr = gb.dmaCurrentSrc - 1
		}
	}
	data := gb.readMap(addr)

	if gb.busForAddr(addr) == busMain && addr < 0xFF00 {
		if gb.returnedOpenBus {
			gb.returnedOpenBus = false
		} else {
			gb.dataBus = data
			gb.dataBusDecayCountdown = gb.dataBusDecay
		}
	}
	return data
}

func (gb *GB) writeMbc(addr uint16, value uint8) {
	switch gb.cart.mbcType {
	case noMbc:
		return
	case mbc1:
		switch addr & 0xF000 {
		case 0x0000, 0x1000:
			gb.mbcRamEnable = value&0xF == 0xA
		case 0x2000, 0x3000:
			gb.mbc1BankLow = value & 0x1F
		case 0x4000, 0x5000:
			gb.mbc1BankHigh = value & 0x3
		case 0x6000, 0x7000:
			gb.mbc1Mode = value & 1
		}
	case mbc2:
		switch addr & 0x4100 {
		case 0x0000:
			gb.mbcRamEnable = value&0xF == 0xA
		case 0x0100:
			gb.mbc2RomBank = value & 0xF
		}
	case mbc3:
		switch addr & 0xF000 {
		case 0x0000, 0x1000:
			gb.mbcRamEnable = value&0xF == 0xA
		case 0x2000, 0x3000:
			gb.mbc3RomBank = value
		case 0x4000, 0x5000:
			gb.mbc3RamBank = value & 7
			gb.mbc3RtcMapped = value&8 != 0
		case 0x6000, 0x7000:
			// RTC latch: no RTC in this port.
		}
	case mbc5:
		switch addr & 0xF000 {
		case 0x0000, 0x1000:
			gb.mbcRamEnable = value == 0x0A
		case 0x2000:
			gb.mbc5RomBankLow = value
		case 0x3000:
			gb.mbc5RomBankHigh = value & 1
		case 0x4000, 0x5000:
			if gb.cart.hasRumble {
				if (value&8 != 0) != (gb.rumbleStrength != 0) {
					if gb.rumbleStrength != 0 {
						gb.rumbleStrength = 0
					} else {
						gb.rumbleStrength = 3
					}
				}
				value &= 7
			}
			gb.mbc5RamBank = value & 0xF
		}
	}
	gb.updateMbcMappings()
}

func (gb *GB) writeVRAM(addr uint16, value uint8) {
	gb.displaySync()
	if gb.vramWriteBlocked {
		return
	}
	gb.vram[int(addr&0x1FFF)+gb.vramBankOffset()] = value
}

func (gb *GB) writeMbcRAM(addr uint16, value uint8) {
	if !gb.mbcRamEnable {
		return
	}

	if gb.cart.hasRTC && gb.mbc3RtcMapped {
		return
	}

	if gb.mbcRam == nil || gb.mbcRamSize == 0 {
		return
	}

	effectiveBank := gb.mbcRamBank
	if gb.cart.mbcType == mbc3 && !gb.isMbc30 {
		if gb.cart.hasRTC {
			if effectiveBank > 3 {
				return
			}
		}
		effectiveBank &= 0x3
	}

	gb.mbcRam[(uint32(addr&0x1FFF)+uint32(effectiveBank)*0x2000)&(gb.mbcRamSize-1)] = value
}

func (gb *GB) writeRAM(addr uint16, value uint8) {
	gb.ram[addr&0x0FFF] = value
}

func (gb *GB) writeBankedRAM(addr uint16, value uint8) {
	gb.ram[int(addr&0x0FFF)+int(gb.cgbRamBank)*0x1000] = value
}

func (gb *GB) writeOAM(addr uint8, value uint8) {
	if addr < 0xA0 {
		gb.oam[addr] = value
		return
	}
	// CGB-E and DMG-B: writes outside OAM are ignored.
}

func (gb *GB) writeHighMemory(addr uint16, value uint8) {
	if addr < 0xFE00 {
		gb.writeBankedRAM(addr, value)
		return
	}

	if addr < 0xFF00 {
		gb.displaySync()
		if gb.oamWriteBlocked {
			gb.triggerOamBug(addr)
			return
		}

		if gb.isDmaActive() {
			return
		}

		if gb.isCGB {
			gb.writeOAM(uint8(addr), value)
			return
		}

		if addr < 0xFEA0 {
			if gb.accessedOamRow == 0xA0 {
				for i := uint16(0); i < 8; i++ {
					if i&6 != addr&6 {
						gb.oam[(addr&0xF8)+i] = gb.oam[0x98+i]
					} else {
						gb.oam[(addr&0xF8)+i] = uint8(bitwiseGlitch(uint16(gb.oam[(addr&0xF8)+i]), uint16(gb.oam[0x9C]), uint16(gb.oam[0x98+i])))
					}
				}
			}

			gb.oam[addr&0xFF] = value

			if gb.accessedOamRow == 0 {
				gb.oam[0] = uint8(bitwiseGlitch(uint16(gb.oam[0]),
					uint16(gb.oam[addr&0xF8]),
					uint16(gb.oam[addr&0xFE])))
				gb.oam[1] = uint8(bitwiseGlitch(uint16(gb.oam[1]),
					uint16(gb.oam[(addr&0xF8)+1]),
					uint16(gb.oam[(addr&0xFE)|1])))
				for i := uint16(2); i < 8; i++ {
					gb.oam[i] = gb.oam[(addr&0xF8)+i]
				}
			}
		} else if gb.accessedOamRow == 0 {
			gb.oam[addr&0x7] = value
		}
		return
	}

	if addr < 0xFF80 {
		gb.syncPpuIfNeeded(uint8(addr))

		switch uint8(addr) {
		case ioWX:
			gb.io[ioWX] = value
			gb.updateWxGlitch()
			return

		case ioIF, ioSCX, ioSCY, ioBGP, ioOBP0, ioOBP1, ioSB, ioPSWX, ioPSWY, ioPSW, ioPGB:
			gb.io[uint8(addr)] = value
			return
		case ioOPRI:
			if (!gb.bootRomFinished || gb.io[ioKEY0]&8 != 0) && gb.isCGB {
				gb.io[ioOPRI] = value
				if value&1 != 0 {
					gb.objectPriority = objectPriorityX
				} else {
					gb.objectPriority = objectPriorityIndex
				}
			} else if gb.cgbMode {
				gb.io[ioOPRI] = value
			}
			return
		case ioWY:
			gb.io[ioWY] = value
			gb.wyCheckScheduled = true
			return

		case ioLYC:
			if gb.displayState == 29 && gb.isCGB {
				gb.lyForComparison = 153
				gb.statUpdate()
				gb.lyForComparison = 0
			}

			gb.io[ioLYC] = value

			if !gb.isCGB || (gb.displayState != 35 &&
				gb.displayState != 26 &&
				gb.displayState != 15 &&
				gb.displayState != 16) {

				if gb.displayState == 14 && gb.isCGB {
					gb.lyForComparison = 153
					gb.statUpdate()
					gb.lyForComparison = 0xFFFF
				} else {
					gb.statUpdate()
				}
			}
			return

		case ioTIMA:
			if gb.timaReloadState != timaReloaded {
				gb.io[ioTIMA] = value
			}
			return

		case ioTMA:
			gb.io[ioTMA] = value
			if gb.timaReloadState != timaRunning {
				gb.io[ioTIMA] = value
			}
			return

		case ioTAC:
			gb.emulateTimerGlitch(gb.io[ioTAC], value)
			gb.io[ioTAC] = value
			return

		case ioLCDC:
			if value&lcdcEnable != 0 && gb.io[ioLCDC]&lcdcEnable == 0 {
				// LCD turned on
				if !gb.lcdDisabledOutsideOfVblank && gb.cyclesSinceVblankCallback > 10*456 {
					gb.displayVblank(VblankArtificial)
				}

				gb.displayCycles = 0
				gb.displayState = 0
				gb.doubleSpeedAlignment = 0
				gb.cyclesForLine = 0
				gb.frameSkipState = frameskipLCDTurnedOn
				gb.timingSync()
			} else if value&lcdcEnable == 0 && gb.io[ioLCDC]&lcdcEnable != 0 {
				gb.doubleSpeedAlignment = 0
				if gb.model <= ModelCGBE {
					gb.isOddFrame = !gb.isOddFrame
				}
				gb.timingSync()
				gb.lcdOff()
			}
			if !gb.isCGB && gb.io[ioLCDC]&lcdcObjEn != 0 && value&lcdcObjEn == 0 {
				if gb.duringObjectFetch {
					gb.cyclesForLine += uint16(gb.displayCycles / 2)
					gb.displayCycles = 0
					gb.objectFetchAborted = true
				}
			}
			gb.io[ioLCDC] = value
			gb.wyCheckScheduled = true
			return

		case ioSTAT:
			gb.io[ioSTAT] &= 7
			gb.io[ioSTAT] |= value &^ 7
			gb.io[ioSTAT] |= 0x80

			if gb.cgbDoubleSpeed &&
				gb.displayState == 8 &&
				gb.oamSearchIndex == 0 &&
				gb.displayCycles == 0 &&
				value&0x20 != 0 {
				gb.modeForInterrupt = 2
				gb.statUpdate()
				gb.modeForInterrupt = 0xFF
			} else {
				gb.statUpdate()
			}
			return

		case ioDIV:
			gb.duringDivWrite = true
			gb.setInternalDivCounter(0)
			gb.duringDivWrite = false
			gb.divState = 0
			gb.divCycles = 0
			return

		case ioJOYP:
			if gb.io[ioJOYP]&0x30 != value&0x30 {
				if !gb.isCGB {
					if gb.joypSwitchingDelay != 0 {
						gb.io[ioJOYP] = (gb.joypSwitchValue & 0xF0) | (gb.io[ioJOYP] & 0x0F)
					}
					gb.joypSwitchValue = value
					var delay uint8
					switch ((gb.io[ioJOYP] & 0x30) >> 4) | ((value & 0x30) >> 2) {
					case 0x4:
						delay = 48
					case 0x6:
						delay = 48
					case 0x8:
						delay = 24
					case 0x9:
						delay = 24
					case 0xC:
						delay = 48
					case 0xD:
						delay = 24
					case 0xE:
						delay = 48
					}
					if delay > gb.joypSwitchingDelay {
						gb.joypSwitchingDelay = delay
					}
					if gb.joypSwitchingDelay != 0 {
						value &= gb.io[ioJOYP]
						gb.joypadIsStable = false
					}
				}
				gb.io[ioJOYP] = (value & 0xF0) | (gb.io[ioJOYP] & 0x0F)
				gb.updateJoyp()
			}
			return

		case ioBANK:
			gb.bootRomFinished = gb.bootRomFinished || value&1 != 0
			return

		case ioKEY0:
			if gb.isCGB && !gb.bootRomFinished {
				gb.cgbMode = value&0xC == 0
				gb.io[ioKEY0] = value
			}
			return

		case ioDMA:
			gb.dmaRestarting = gb.dmaCurrentDest != 0xA1 && gb.dmaCurrentDest != 0xA0
			gb.dmaCycles = 0
			gb.dmaCyclesModulo = 2
			gb.dmaCurrentDest = 0xFF
			gb.dmaCurrentSrc = uint16(value) << 8
			gb.io[ioDMA] = value
			gb.statUpdate()
			return
		case ioSVBK:
			if gb.cgbMode || (gb.isCGB && !gb.bootRomFinished) {
				gb.cgbRamBank = value & 0x7
				if gb.cgbRamBank == 0 {
					gb.cgbRamBank++
				}
				gb.io[ioSVBK] = value | ^uint8(0x7)
			}
			return
		case ioVBK:
			if !gb.cgbMode {
				return
			}
			gb.cgbVramBank = value&0x1 != 0
			return

		case ioBGPI, ioOBPI:
			if !gb.isCGB {
				return
			}
			gb.io[uint8(addr)] = value
			return
		case ioBGPD, ioOBPD:
			if !gb.cgbMode && gb.bootRomFinished {
				return
			}

			indexReg := uint8(addr) - 1
			if gb.cgbPalettesBlocked {
				if gb.io[indexReg]&0x80 != 0 {
					gb.io[indexReg]++
					gb.io[indexReg] |= 0x80
				}
				return
			}
			if uint8(addr) == ioBGPD {
				gb.bgPalData[gb.io[indexReg]&0x3F] = value
			} else {
				gb.objPalData[gb.io[indexReg]&0x3F] = value
			}
			gb.paletteChanged(uint8(addr) == ioBGPD, gb.io[indexReg]&0x3F)
			if gb.io[indexReg]&0x80 != 0 {
				gb.io[indexReg]++
				gb.io[indexReg] |= 0x80
			}
			return
		case ioKEY1:
			if !gb.cgbMode {
				return
			}
			gb.io[ioKEY1] = value
			return
		case ioHDMA1:
			if gb.cgbMode {
				gb.hdmaCurrentSrc &= 0xF0
				gb.hdmaCurrentSrc |= uint16(value) << 8
			}
			if gb.hdmaCurrentSrc >= 0xE000 {
				gb.hdmaCurrentSrc |= 0xF000
			}
			return
		case ioHDMA2:
			if gb.cgbMode {
				gb.hdmaCurrentSrc &= 0xFF00
				gb.hdmaCurrentSrc |= uint16(value & 0xF0)
			}
			return
		case ioHDMA3:
			if gb.cgbMode {
				gb.hdmaCurrentDest &= 0xF0
				gb.hdmaCurrentDest |= uint16(value) << 8
			}
			return
		case ioHDMA4:
			if gb.cgbMode {
				gb.hdmaCurrentDest &= 0xFF00
				gb.hdmaCurrentDest |= uint16(value & 0xF0)
			}
			return
		case ioHDMA5:
			if !gb.cgbMode {
				return
			}
			gb.hdmaStepsLeft = (value & 0x7F) + 1
			if value&0x80 == 0 && gb.hdmaOnHblank {
				gb.hdmaOnHblank = false
				return
			}
			gb.hdmaOn = value&0x80 == 0
			gb.hdmaOnHblank = value&0x80 != 0
			if gb.hdmaOnHblank && gb.io[ioSTAT]&3 == 0 && gb.displayState != 7 {
				gb.hdmaOn = true
			}
			return

		case ioSC:
			gb.serialCount = 0
			if !gb.cgbMode {
				value |= 2
			}
			if gb.serialMasterClock {
				gb.serialMasterEdge()
			}
			gb.io[ioSC] = value | ^uint8(0x83)
			if gb.cgbMode && value&2 != 0 {
				gb.serialMask = 4
			} else {
				gb.serialMask = 0x80
			}
			return

		case ioRP:
			if !gb.isCGB {
				return
			}
			gb.io[ioRP] = value
			return

		default:
			if uint8(addr) >= ioNR10 && uint8(addr) <= ioWavEnd {
				gb.apuWrite(uint8(addr), value)
				return
			}
			return
		}
	}

	if addr == 0xFFFF {
		gb.displaySync()
		gb.interruptEnable = value
		return
	}

	gb.hram[addr-0xFF80] = value
}

func (gb *GB) writeMap(addr uint16, value uint8) {
	switch addr >> 12 {
	case 0, 1, 2, 3, 4, 5, 6, 7:
		gb.writeMbc(addr, value)
	case 8, 9:
		gb.writeVRAM(addr, value)
	case 0xA, 0xB:
		gb.writeMbcRAM(addr, value)
	case 0xC, 0xE:
		gb.writeRAM(addr, value)
	case 0xD:
		gb.writeBankedRAM(addr, value)
	default:
		gb.writeHighMemory(addr, value)
	}
}

// writeMemory is GB_write_memory.
func (gb *GB) writeMemory(addr uint16, value uint8) {
	if gb.busForAddr(addr) == busMain && addr < 0xFF00 {
		gb.dataBus = value
		gb.dataBusDecayCountdown = gb.dataBusDecay
	}

	if gb.isAddrInDmaUse(addr) {
		oamWrite := addr >= 0xFE00
		if gb.isCGB && gb.busForAddr(addr) == busMain && gb.dmaCurrentSrc >= 0xE000 {
			return
		}

		if gb.isCGB && (gb.dmaCurrentSrc < 0xC000 || gb.dmaCurrentSrc >= 0xE000) && addr >= 0xC000 {
			addr = ((gb.dmaCurrentSrc - 1) & 0x1000) | (addr & 0xFFF) | 0xC000
			gb.writeMap(addr, value)
			return
		} else if gb.isCGB && gb.dmaCurrentSrc >= 0xE000 && addr >= 0xC000 {
			addr = ((gb.dmaCurrentSrc - 1) & 0x1000) | (addr & 0xFFF) | 0xC000
		} else {
			addr = gb.dmaCurrentSrc - 1
		}
		if gb.isCGB || addr >= 0xA000 {
			if addr < 0xA000 {
				gb.oam[gb.dmaCurrentDest-1] = 0
			} else if gb.model < modelCGB0 || gb.model == modelCGBB {
				gb.oam[gb.dmaCurrentDest-1] &= value
			} else if (gb.model < modelCGBC || gb.model > ModelCGBE) && !oamWrite {
				gb.oam[gb.dmaCurrentDest-1] = value
			}
			if gb.model < ModelCGBE || addr >= 0xA000 {
				return
			}
		}
	}
	gb.writeMap(addr, value)
}

func (gb *GB) isDmaActive() bool {
	return gb.dmaCurrentDest != 0xA1
}

// dmaRun is GB_dma_run.
func (gb *GB) dmaRun() {
	if gb.dmaCurrentDest == 0xA1 {
		return
	}
	if gb.halted || gb.stopped {
		return
	}
	cycles := int32(gb.dmaCycles) + int32(gb.dmaCyclesModulo)
	gb.inDmaRead = true
	for cycles >= 4 {
		cycles -= 4
		if gb.dmaCurrentDest >= 0xA0 {
			gb.dmaCurrentDest++
			if gb.displayState == 8 {
				gb.io[ioSTAT] |= 2
				gb.statUpdate()
			}
			break
		}
		if gb.hdmaInProgress && (gb.hdmaStepsLeft > 1 || gb.hdmaCurrentDest&0xF != 0xF) {
			gb.dmaCurrentDest++
		} else if gb.dmaCurrentSrc < 0xE000 {
			d := gb.dmaCurrentDest
			gb.dmaCurrentDest++
			gb.oam[d] = gb.readMemory(gb.dmaCurrentSrc)
		} else {
			if gb.isCGB {
				gb.oam[gb.dmaCurrentDest] = 0xFF
				gb.dmaCurrentDest++
			} else {
				d := gb.dmaCurrentDest
				gb.dmaCurrentDest++
				gb.oam[d] = gb.readMemory(gb.dmaCurrentSrc &^ 0x2000)
			}
		}

		gb.dmaCurrentSrc++
		gb.dmaPpuVramConflict = false
	}
	gb.inDmaRead = false
	gb.dmaCyclesModulo = int8(cycles)
	gb.dmaCycles = 0
}

// hdmaRun is GB_hdma_run.
func (gb *GB) hdmaRun() {
	var cycles uint8 = 2
	if gb.cgbDoubleSpeed {
		cycles = 4
	}
	gb.addrForHdmaConflict = 0xFFFF
	vramBase := uint16(0)
	if gb.cgbVramBank {
		vramBase = 0x2000
	}
	gb.hdmaInProgress = true
	gb.advanceCycles(cycles)
	for gb.hdmaOn {
		b := gb.dataBus
		gb.addrForHdmaConflict = 0xFFFF

		if gb.hdmaCurrentSrc < 0x8000 ||
			gb.hdmaCurrentSrc&0xE000 == 0xC000 ||
			gb.hdmaCurrentSrc&0xE000 == 0xA000 {
			b = gb.readMemory(gb.hdmaCurrentSrc)
		}
		if gb.isDmaActive() && (gb.dmaCyclesModulo == 2 || gb.cgbDoubleSpeed) {
			gb.writeOAM(uint8(gb.hdmaCurrentSrc), b)
		}
		gb.hdmaCurrentSrc++
		gb.advanceCycles(cycles)
		if gb.addrForHdmaConflict == 0xFFFF {
			addr := gb.hdmaCurrentDest & 0x1FFF
			gb.hdmaCurrentDest++
			gb.vram[vramBase+addr] = b
			if gb.vramWriteBlocked {
				gb.vram[(vramBase^0x2000)+addr] = b
			}
		} else {
			if gb.model == ModelCGBE || gb.cgbDoubleSpeed {
				gb.addrForHdmaConflict &= 0x1FFF
				addr := gb.hdmaCurrentDest & gb.addrForHdmaConflict & 0x1FFF
				gb.vram[vramBase+addr] = b
				if gb.vramWriteBlocked {
					gb.vram[(vramBase^0x2000)+addr] = b
				}
			}
			gb.hdmaCurrentDest++
		}

		if gb.hdmaCurrentDest&0xF == 0 {
			gb.hdmaStepsLeft--
			if gb.hdmaStepsLeft == 0 || gb.hdmaCurrentDest == 0 {
				gb.hdmaOn = false
				gb.hdmaOnHblank = false
			} else if gb.hdmaOnHblank {
				gb.hdmaOn = false
			}
		}
	}
	gb.hdmaInProgress = false
	if !gb.cgbDoubleSpeed {
		gb.advanceCycles(2)
	}
}
