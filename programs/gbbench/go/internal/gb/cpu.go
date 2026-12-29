package gb

// Translation of sm83_cpu.c.

type conflict uint8

const (
	conflictReadOld conflict = iota
	conflictReadNew
	conflictWriteCPU
	conflictStatCGB
	conflictStatDMG
	conflictPaletteDMG
	conflictPaletteCGB
	conflictDMGLCDC
	conflictSGBLCDC
	conflictWXDMG
	conflictLCDCCGB
	conflictLCDCCGBDouble
	conflictStatCGBDouble
	conflictNR10CGBDouble
	conflictSCXDMGAndCGBDouble
)

var cgbConflictMap = func() (m [0x80]conflict) {
	m[ioLCDC] = conflictLCDCCGB
	m[ioIF] = conflictWriteCPU
	m[ioLYC] = conflictWriteCPU
	m[ioWY] = conflictReadOld
	m[ioSTAT] = conflictStatCGB
	m[ioBGP] = conflictPaletteCGB
	m[ioOBP0] = conflictPaletteCGB
	m[ioOBP1] = conflictPaletteCGB
	m[ioSCX] = conflictReadOld
	m[ioWX] = conflictWriteCPU
	return
}()

var cgbDoubleConflictMap = func() (m [0x80]conflict) {
	m[ioLCDC] = conflictLCDCCGBDouble
	m[ioIF] = conflictWriteCPU
	m[ioLYC] = conflictReadOld
	m[ioWY] = conflictReadOld
	m[ioSTAT] = conflictStatCGBDouble
	m[ioNR10] = conflictNR10CGBDouble
	m[ioSCX] = conflictSCXDMGAndCGBDouble
	m[ioWX] = conflictReadOld
	return
}()

var dmgConflictMap = func() (m [0x80]conflict) {
	m[ioIF] = conflictWriteCPU
	m[ioLYC] = conflictReadOld
	m[ioLCDC] = conflictDMGLCDC
	m[ioSCY] = conflictReadNew
	m[ioSTAT] = conflictStatDMG
	m[ioBGP] = conflictPaletteDMG
	m[ioOBP0] = conflictPaletteDMG
	m[ioOBP1] = conflictPaletteDMG
	m[ioWY] = conflictReadOld
	m[ioWX] = conflictWXDMG
	m[ioSCX] = conflictSCXDMGAndCGBDouble
	return
}()

func (gb *GB) cycleRead(addr uint16) uint8 {
	if gb.pendingCycles != 0 {
		gb.advanceCycles(uint8(gb.pendingCycles))
	}
	gb.addressBus = addr
	ret := gb.readMemory(addr)
	gb.pendingCycles = 4
	return ret
}

func (gb *GB) cycleWriteIF(value uint8) uint8 {
	gb.advanceCycles(uint8(gb.pendingCycles))
	gb.addressBus = 0xFF00 + ioIF
	old := gb.io[ioIF] & 0x1F
	gb.writeMemory(0xFF00+ioIF, value)
	gb.pendingCycles = 4
	return old
}

func (gb *GB) cycleWrite(addr uint16, value uint8) {
	c := conflictReadOld
	if addr&0xFF80 == 0xFF00 {
		if gb.isCGB {
			if gb.cgbDoubleSpeed {
				c = cgbDoubleConflictMap[addr&0x7F]
			} else {
				c = cgbConflictMap[addr&0x7F]
			}
		} else {
			c = dmgConflictMap[addr&0x7F]
		}
	}
	switch c {
	case conflictReadOld:
		gb.advanceCycles(uint8(gb.pendingCycles))
		gb.writeMemory(addr, value)
		gb.pendingCycles = 4

	case conflictReadNew:
		gb.advanceCycles(uint8(gb.pendingCycles - 1))
		gb.writeMemory(addr, value)
		gb.pendingCycles = 5

	case conflictWriteCPU:
		gb.advanceCycles(uint8(gb.pendingCycles + 1))
		gb.writeMemory(addr, value)
		gb.pendingCycles = 3

	case conflictStatDMG:
		gb.advanceCycles(uint8(gb.pendingCycles))
		gb.displaySync()
		if gb.displayState == 7 && gb.io[ioSTAT]&0x28 == 0x08 {
			gb.writeMemory(addr, ^uint8(0x20))
		} else {
			gb.writeMemory(addr, 0xFF)
		}
		gb.advanceCycles(1)
		gb.writeMemory(addr, value)
		gb.pendingCycles = 3

	case conflictStatCGB:
		oldValue := gb.io[ioSTAT]
		gb.advanceCycles(uint8(gb.pendingCycles))
		gb.writeMemory(addr, (oldValue&0x40)|(value&^0x40))
		gb.advanceCycles(1)
		gb.writeMemory(addr, value)
		gb.pendingCycles = 3

	case conflictStatCGBDouble:
		oldValue := gb.io[ioSTAT]
		gb.advanceCycles(uint8(gb.pendingCycles))
		gb.writeMemory(addr, (value&^8)|(oldValue&8))
		gb.advanceCycles(1)
		gb.writeMemory(addr, value)
		gb.pendingCycles = 3

	case conflictPaletteDMG:
		gb.advanceCycles(uint8(gb.pendingCycles - 2))
		oldValue := gb.readMemory(addr)
		gb.writeMemory(addr, value|oldValue)
		gb.advanceCycles(1)
		gb.writeMemory(addr, value)
		gb.pendingCycles = 5

	case conflictPaletteCGB:
		if gb.model >= modelCGBD {
			gb.advanceCycles(uint8(gb.pendingCycles - 2))
			gb.writeMemory(addr, value)
			gb.pendingCycles = 6
		} else {
			gb.advanceCycles(uint8(gb.pendingCycles - 1))
			gb.writeMemory(addr, value)
			gb.pendingCycles = 5
		}

	case conflictDMGLCDC:
		oldValue := gb.readMemory(addr)
		gb.advanceCycles(uint8(gb.pendingCycles - 2))
		gb.displaySync()
		if gb.model != modelMGB && gb.positionInLine == 0 && value&lcdcObjEn == 0 {
			oldValue &^= lcdcObjEn
		} else if gb.duringObjectFetch && value&lcdcObjEn == 0 {
			oldValue &^= lcdcObjEn
		}

		gb.writeMemory(addr, oldValue|(value&lcdcBgEn))
		gb.advanceCycles(1)
		gb.writeMemory(addr, value)

		if oldValue&lcdcWinEnable != 0 && value&lcdcWinEnable == 0 && gb.windowIsBeingFetched {
			gb.disableWindowPixelInsertionGlitch = true
		}
		gb.pendingCycles = 5

	case conflictWXDMG:
		gb.advanceCycles(uint8(gb.pendingCycles))
		gb.writeMemory(addr, value)
		gb.wxJustChanged = true
		gb.advanceCycles(1)
		gb.wxJustChanged = false
		gb.pendingCycles = 3

	case conflictLCDCCGB:
		old := gb.io[ioLCDC]
		if (^value&old)&lcdcTileSel != 0 {
			gb.advanceCycles(uint8(gb.pendingCycles))
			gb.writeMemory(addr, value)
			gb.tileSelGlitch = true
			gb.advanceCycles(1)
			gb.tileSelGlitch = false
			gb.pendingCycles = 3
		} else {
			gb.advanceCycles(uint8(gb.pendingCycles))
			gb.writeMemory(addr, value)
			gb.pendingCycles = 4
		}

	case conflictLCDCCGBDouble:
		old := gb.io[ioLCDC]
		gb.advanceCycles(uint8(gb.pendingCycles - 2))
		gb.writeMemory(addr, (value&^(lcdcBgEn|lcdcEnable))|(old&(lcdcBgEn|lcdcEnable)))
		gb.tileSelGlitch = (value^old)&lcdcTileSel != 0
		gb.advanceCycles(2)
		gb.tileSelGlitch = false
		gb.writeMemory(addr, value)
		gb.pendingCycles = 4

	case conflictSCXDMGAndCGBDouble:
		gb.advanceCycles(uint8(gb.pendingCycles - 2))
		gb.writeMemory(addr, value)
		gb.pendingCycles = 6

	case conflictNR10CGBDouble:
		gb.advanceCycles(uint8(gb.pendingCycles - 1))
		gb.apuOutput.squareSweepDisableStepping = gb.model <= modelCGBC && value&7 == 0
		gb.advanceCycles(1)
		gb.apuOutput.squareSweepDisableStepping = false
		gb.writeMemory(addr, value)
		gb.pendingCycles = 4
	}
	gb.addressBus = addr
}

func (gb *GB) cycleNoAccess() {
	gb.pendingCycles += 4
}

func (gb *GB) cycleOamBug(registerID int) {
	if gb.pendingCycles != 0 {
		gb.advanceCycles(uint8(gb.pendingCycles))
	}
	gb.addressBus = gb.regs[registerID]
	gb.triggerOamBug(gb.regs[registerID])
	gb.pendingCycles = 4
}

func (gb *GB) flushPendingCycles() {
	if gb.pendingCycles != 0 {
		gb.advanceCycles(uint8(gb.pendingCycles))
	}
	gb.pendingCycles = 0
}

func ill(gb *GB, opcode uint8) {
	gb.interruptEnable = 0
	gb.halted = true
}

func nop(gb *GB, opcode uint8) {}

func (gb *GB) enterStopMode() {
	gb.writeMemory(0xFF00+ioDIV, 0)
	if !gb.ime {
		gb.divCycles = -4
	}
	gb.stopped = true
	gb.allowHdmaOnWake = gb.io[ioSTAT]&3 != 0
	gb.oamPpuBlocked = !gb.oamReadBlocked
	gb.vramPpuBlocked = !gb.vramReadBlocked
	gb.cgbPalettesPpuBlocked = !gb.cgbPalettesBlocked
}

func (gb *GB) leaveStopMode() {
	gb.stopped = false
	if gb.hdmaOnHblank && gb.io[ioSTAT]&3 == 0 && gb.allowHdmaOnWake {
		gb.hdmaOn = true
	}
	gb.dmaCycles = 4
	gb.dmaRun()
	gb.oamPpuBlocked = false
	gb.vramPpuBlocked = false
	gb.cgbPalettesPpuBlocked = false
}

func stop(gb *GB, opcode uint8) {
	gb.flushPendingCycles()
	gb.readMemory(gb.regs[regPC])
	if gb.io[ioJOYP]&0x30 != 0x30 {
		gb.joypAccessed = true
	}
	exitByJoyp := gb.io[ioJOYP]&0xF != 0xF
	speedSwitch := gb.io[ioKEY1]&0x1 != 0 && !exitByJoyp
	immediateExit := speedSwitch || exitByJoyp
	interruptPending := gb.interruptEnable&gb.io[ioIF]&0x1F != 0
	if !exitByJoyp {
		if !immediateExit {
			gb.dmaRun()
		}
		gb.enterStopMode()
	}

	if !interruptPending {
		gb.fetchPC()
	}

	if speedSwitch {
		gb.flushPendingCycles()

		if gb.io[ioLCDC]&lcdcEnable != 0 && gb.cgbDoubleSpeed {
			if gb.doubleSpeedAlignment&7 != 0 {
				gb.speedSwitchFreeze = 2
			}
		}

		if gb.cgbDoubleSpeed {
			gb.cgbDoubleSpeed = false
		} else {
			gb.speedSwitchCountdown = 6
			gb.speedSwitchFreeze = 1
		}

		if !interruptPending {
			gb.speedSwitchHaltCountdown = 0x20008
			gb.speedSwitchFreeze = 5
		}

		gb.io[ioKEY1] = 0
	}

	if immediateExit {
		gb.leaveStopMode()
		if !interruptPending {
			gb.dmaRun()
			gb.halted = true
			gb.justHalted = true
			gb.allowHdmaOnWake = gb.io[ioSTAT]&3 != 0
		} else {
			gb.speedSwitchHaltCountdown = 0
		}
	}
}

// fetchPC is cycle_read(gb, gb->pc++).
func (gb *GB) fetchPC() uint8 {
	pc := gb.regs[regPC]
	gb.regs[regPC]++
	return gb.cycleRead(pc)
}

// popSP is cycle_read(gb, gb->sp++).
func (gb *GB) popSP() uint8 {
	sp := gb.regs[regSP]
	gb.regs[regSP]++
	return gb.cycleRead(sp)
}

func ldRrD16(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	value := uint16(gb.fetchPC())
	value |= uint16(gb.fetchPC()) << 8
	gb.regs[registerID] = value
}

func ldDrrA(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	gb.cycleWrite(gb.regs[registerID], uint8(gb.regs[regAF]>>8))
}

func incRr(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	gb.cycleOamBug(registerID)
	gb.regs[registerID]++
}

func incHr(gb *GB, opcode uint8) {
	registerID := (int(opcode>>4) + 1) & 0x03
	gb.regs[registerID] += 0x100
	gb.regs[regAF] &^= flagN | flagZ | flagH

	if gb.regs[registerID]&0x0F00 == 0 {
		gb.regs[regAF] |= flagH
	}
	if gb.regs[registerID]&0xFF00 == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func decHr(gb *GB, opcode uint8) {
	registerID := (int(opcode>>4) + 1) & 0x03
	gb.regs[registerID] -= 0x100
	gb.regs[regAF] &^= flagZ | flagH
	gb.regs[regAF] |= flagN

	if gb.regs[registerID]&0x0F00 == 0xF00 {
		gb.regs[regAF] |= flagH
	}
	if gb.regs[registerID]&0xFF00 == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func ldHrD8(gb *GB, opcode uint8) {
	registerID := (int(opcode>>4) + 1) & 0x03
	gb.regs[registerID] &= 0xFF
	gb.regs[registerID] |= uint16(gb.fetchPC()) << 8
}

func rlca(gb *GB, opcode uint8) {
	carry := gb.regs[regAF]&0x8000 != 0
	gb.regs[regAF] = (gb.regs[regAF] & 0xFF00) << 1
	if carry {
		gb.regs[regAF] |= flagC | 0x0100
	}
}

func rla(gb *GB, opcode uint8) {
	bit7 := gb.regs[regAF]&0x8000 != 0
	carry := gb.regs[regAF]&flagC != 0
	gb.regs[regAF] = (gb.regs[regAF] & 0xFF00) << 1
	if carry {
		gb.regs[regAF] |= 0x0100
	}
	if bit7 {
		gb.regs[regAF] |= flagC
	}
}

func ldDa16Sp(gb *GB, opcode uint8) {
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	gb.cycleWrite(addr, uint8(gb.regs[regSP]))
	gb.cycleWrite(addr+1, uint8(gb.regs[regSP]>>8))
}

func addHlRr(gb *GB, opcode uint8) {
	hl := gb.regs[regHL]
	gb.cycleNoAccess()
	registerID := int(opcode>>4) + 1
	rr := gb.regs[registerID]
	gb.regs[regHL] = hl + rr
	gb.regs[regAF] &^= flagN | flagC | flagH

	if ((uint32(hl)&0xFFF)+(uint32(rr)&0xFFF))&0x1000 != 0 {
		gb.regs[regAF] |= flagH
	}
	if (uint32(hl)+uint32(rr))&0x10000 != 0 {
		gb.regs[regAF] |= flagC
	}
}

func ldADrr(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	gb.regs[regAF] &= 0xFF
	gb.regs[regAF] |= uint16(gb.cycleRead(gb.regs[registerID])) << 8
}

func decRr(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	gb.cycleOamBug(registerID)
	gb.regs[registerID]--
}

func incLr(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	value := uint8(gb.regs[registerID]) + 1
	gb.regs[registerID] = (gb.regs[registerID] & 0xFF00) | uint16(value)

	gb.regs[regAF] &^= flagN | flagZ | flagH
	if gb.regs[registerID]&0x0F == 0 {
		gb.regs[regAF] |= flagH
	}
	if gb.regs[registerID]&0xFF == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func decLr(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	value := uint8(gb.regs[registerID]) - 1
	gb.regs[registerID] = (gb.regs[registerID] & 0xFF00) | uint16(value)

	gb.regs[regAF] &^= flagZ | flagH
	gb.regs[regAF] |= flagN
	if gb.regs[registerID]&0x0F == 0xF {
		gb.regs[regAF] |= flagH
	}
	if gb.regs[registerID]&0xFF == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func ldLrD8(gb *GB, opcode uint8) {
	registerID := int(opcode>>4) + 1
	gb.regs[registerID] &= 0xFF00
	gb.regs[registerID] |= uint16(gb.fetchPC())
}

func rrca(gb *GB, opcode uint8) {
	carry := gb.regs[regAF]&0x100 != 0
	gb.regs[regAF] = (gb.regs[regAF] >> 1) & 0xFF00
	if carry {
		gb.regs[regAF] |= flagC | 0x8000
	}
}

func rra(gb *GB, opcode uint8) {
	bit1 := gb.regs[regAF]&0x0100 != 0
	carry := gb.regs[regAF]&flagC != 0
	gb.regs[regAF] = (gb.regs[regAF] >> 1) & 0xFF00
	if carry {
		gb.regs[regAF] |= 0x8000
	}
	if bit1 {
		gb.regs[regAF] |= flagC
	}
}

func jrR8(gb *GB, opcode uint8) {
	offset := int8(gb.fetchPC())
	gb.cycleOamBug(regPC)
	gb.regs[regPC] += uint16(offset)
}

func conditionCode(gb *GB, opcode uint8) bool {
	switch (opcode >> 3) & 0x3 {
	case 0:
		return gb.regs[regAF]&flagZ == 0
	case 1:
		return gb.regs[regAF]&flagZ != 0
	case 2:
		return gb.regs[regAF]&flagC == 0
	default:
		return gb.regs[regAF]&flagC != 0
	}
}

func jrCcR8(gb *GB, opcode uint8) {
	offset := int8(gb.fetchPC())
	if conditionCode(gb, opcode) {
		gb.regs[regPC] += uint16(offset)
		gb.cycleOamBug(regPC)
	}
}

func daa(gb *GB, opcode uint8) {
	result := int16(gb.regs[regAF] >> 8)

	gb.regs[regAF] &^= 0xFF00 | flagZ

	if gb.regs[regAF]&flagN != 0 {
		if gb.regs[regAF]&flagH != 0 {
			result = (result - 0x06) & 0xFF
		}
		if gb.regs[regAF]&flagC != 0 {
			result -= 0x60
		}
	} else {
		if gb.regs[regAF]&flagH != 0 || result&0x0F > 0x09 {
			result += 0x06
		}
		if gb.regs[regAF]&flagC != 0 || result > 0x9F {
			result += 0x60
		}
	}

	if result&0xFF == 0 {
		gb.regs[regAF] |= flagZ
	}
	if result&0x100 == 0x100 {
		gb.regs[regAF] |= flagC
	}
	gb.regs[regAF] &^= flagH
	gb.regs[regAF] |= uint16(int32(result) << 8)
}

func cpl(gb *GB, opcode uint8) {
	gb.regs[regAF] ^= 0xFF00
	gb.regs[regAF] |= flagH | flagN
}

func scf(gb *GB, opcode uint8) {
	gb.regs[regAF] |= flagC
	gb.regs[regAF] &^= flagH | flagN
}

func ccf(gb *GB, opcode uint8) {
	gb.regs[regAF] ^= flagC
	gb.regs[regAF] &^= flagH | flagN
}

func ldDhliA(gb *GB, opcode uint8) {
	hl := gb.regs[regHL]
	gb.regs[regHL]++
	gb.cycleWrite(hl, uint8(gb.regs[regAF]>>8))
}

func ldDhldA(gb *GB, opcode uint8) {
	hl := gb.regs[regHL]
	gb.regs[regHL]--
	gb.cycleWrite(hl, uint8(gb.regs[regAF]>>8))
}

func ldADhli(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF
	hl := gb.regs[regHL]
	gb.regs[regHL]++
	gb.regs[regAF] |= uint16(gb.cycleRead(hl)) << 8
}

func ldADhld(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF
	hl := gb.regs[regHL]
	gb.regs[regHL]--
	gb.regs[regAF] |= uint16(gb.cycleRead(hl)) << 8
}

func incDhl(gb *GB, opcode uint8) {
	value := gb.cycleRead(gb.regs[regHL]) + 1
	gb.cycleWrite(gb.regs[regHL], value)

	gb.regs[regAF] &^= flagN | flagZ | flagH
	if value&0x0F == 0 {
		gb.regs[regAF] |= flagH
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func decDhl(gb *GB, opcode uint8) {
	value := gb.cycleRead(gb.regs[regHL]) - 1
	gb.cycleWrite(gb.regs[regHL], value)

	gb.regs[regAF] &^= flagZ | flagH
	gb.regs[regAF] |= flagN
	if value&0x0F == 0x0F {
		gb.regs[regAF] |= flagH
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func ldDhlD8(gb *GB, opcode uint8) {
	data := gb.fetchPC()
	gb.cycleWrite(gb.regs[regHL], data)
}

func getSrcValue(gb *GB, opcode uint8) uint8 {
	srcRegisterID := (int(opcode>>1) + 1) & 3
	srcLow := opcode & 1
	if srcRegisterID == regAF {
		if srcLow != 0 {
			return uint8(gb.regs[regAF] >> 8)
		}
		return gb.cycleRead(gb.regs[regHL])
	}
	if srcLow != 0 {
		return uint8(gb.regs[srcRegisterID])
	}
	return uint8(gb.regs[srcRegisterID] >> 8)
}

func setSrcValue(gb *GB, opcode uint8, value uint8) {
	srcRegisterID := (int(opcode>>1) + 1) & 3
	srcLow := opcode & 1

	if srcRegisterID == regAF {
		if srcLow != 0 {
			gb.regs[regAF] &= 0xFF
			gb.regs[regAF] |= uint16(value) << 8
		} else {
			gb.cycleWrite(gb.regs[regHL], value)
		}
	} else {
		if srcLow != 0 {
			gb.regs[srcRegisterID] &= 0xFF00
			gb.regs[srcRegisterID] |= uint16(value)
		} else {
			gb.regs[srcRegisterID] &= 0xFF
			gb.regs[srcRegisterID] |= uint16(value) << 8
		}
	}
}

// ld_b_b fires the debugger only; the debugger is disabled.
func ldBB(gb *GB, opcode uint8) {}

func addAR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	addA(gb, value)
}

func addA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] = uint16(a+value) << 8
	if a+value == 0 {
		gb.regs[regAF] |= flagZ
	}
	if (a&0xF)+(value&0xF) > 0x0F {
		gb.regs[regAF] |= flagH
	}
	if uint32(a)+uint32(value) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func adcAR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	a := uint8(gb.regs[regAF] >> 8)
	carry := b2u8(gb.regs[regAF]&flagC != 0)
	gb.regs[regAF] = uint16(a+value+carry) << 8

	if a+value+carry == 0 {
		gb.regs[regAF] |= flagZ
	}
	if (a&0xF)+(value&0xF)+carry > 0x0F {
		gb.regs[regAF] |= flagH
	}
	if uint32(a)+uint32(value)+uint32(carry) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func subAR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	subA(gb, value)
}

func subA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] = uint16(a-value)<<8 | flagN
	if a == value {
		gb.regs[regAF] |= flagZ
	}
	if a&0xF < value&0xF {
		gb.regs[regAF] |= flagH
	}
	if a < value {
		gb.regs[regAF] |= flagC
	}
}

func sbcA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	carry := b2u8(gb.regs[regAF]&flagC != 0)
	gb.regs[regAF] = uint16(a-value-carry)<<8 | flagN

	if a-value-carry == 0 {
		gb.regs[regAF] |= flagZ
	}
	if uint32(a&0xF) < uint32(value&0xF)+uint32(carry) {
		gb.regs[regAF] |= flagH
	}
	if uint32(a)-uint32(value)-uint32(carry) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func sbcAR(gb *GB, opcode uint8) {
	sbcA(gb, getSrcValue(gb, opcode))
}

func andA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] = uint16(a&value)<<8 | flagH
	if a&value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func andAR(gb *GB, opcode uint8) { andA(gb, getSrcValue(gb, opcode)) }

func xorA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] = uint16(a^value) << 8
	if a^value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func xorAR(gb *GB, opcode uint8) { xorA(gb, getSrcValue(gb, opcode)) }

func orA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] = uint16(a|value) << 8
	if a|value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func orAR(gb *GB, opcode uint8) { orA(gb, getSrcValue(gb, opcode)) }

func cpA(gb *GB, value uint8) {
	a := uint8(gb.regs[regAF] >> 8)
	gb.regs[regAF] &= 0xFF00
	gb.regs[regAF] |= flagN
	if a == value {
		gb.regs[regAF] |= flagZ
	}
	if a&0xF < value&0xF {
		gb.regs[regAF] |= flagH
	}
	if a < value {
		gb.regs[regAF] |= flagC
	}
}

func cpAR(gb *GB, opcode uint8) { cpA(gb, getSrcValue(gb, opcode)) }

func halt(gb *GB, opcode uint8) {
	gb.cycleRead(gb.regs[regPC])
	gb.pendingCycles = 0

	if gb.interruptEnable&gb.io[ioIF]&0x1F != 0 {
		if gb.ime {
			gb.halted = false
			gb.regs[regPC]--
		} else {
			gb.halted = false
			gb.haltBug = true
		}
	} else {
		gb.halted = true
		gb.allowHdmaOnWake = gb.io[ioSTAT]&3 != 0
	}
	gb.justHalted = true
}

func popRr(gb *GB, opcode uint8) {
	registerID := (int(opcode>>4) + 1) & 3
	gb.regs[registerID] = uint16(gb.popSP())
	gb.regs[registerID] |= uint16(gb.popSP()) << 8
	gb.regs[regAF] &= 0xFFF0
}

func jpCcA16(gb *GB, opcode uint8) {
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	if conditionCode(gb, opcode) {
		gb.cycleNoAccess()
		gb.regs[regPC] = addr
	}
}

func jpA16(gb *GB, opcode uint8) {
	addr := uint16(gb.cycleRead(gb.regs[regPC]))
	addr |= uint16(gb.cycleRead(gb.regs[regPC]+1)) << 8
	gb.cycleNoAccess()
	gb.regs[regPC] = addr
}

func (gb *GB) pushPC() {
	gb.regs[regSP]--
	gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[regPC]>>8))
	gb.regs[regSP]--
	gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[regPC]))
}

func callCcA16(gb *GB, opcode uint8) {
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	if conditionCode(gb, opcode) {
		gb.cycleOamBug(regSP)
		gb.pushPC()
		gb.regs[regPC] = addr
	}
}

func pushRr(gb *GB, opcode uint8) {
	gb.cycleOamBug(regSP)
	registerID := (int(opcode>>4) + 1) & 3
	gb.regs[regSP]--
	gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[registerID]>>8))
	gb.regs[regSP]--
	gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[registerID]))
}

func addAD8(gb *GB, opcode uint8) { addA(gb, gb.fetchPC()) }

func adcAD8(gb *GB, opcode uint8) {
	value := gb.fetchPC()
	a := uint8(gb.regs[regAF] >> 8)
	carry := b2u8(gb.regs[regAF]&flagC != 0)
	gb.regs[regAF] = uint16(a+value+carry) << 8

	if gb.regs[regAF] == 0 {
		gb.regs[regAF] |= flagZ
	}
	if (a&0xF)+(value&0xF)+carry > 0x0F {
		gb.regs[regAF] |= flagH
	}
	if uint32(a)+uint32(value)+uint32(carry) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func subAD8(gb *GB, opcode uint8) { subA(gb, gb.fetchPC()) }
func sbcAD8(gb *GB, opcode uint8) { sbcA(gb, gb.fetchPC()) }
func andAD8(gb *GB, opcode uint8) { andA(gb, gb.fetchPC()) }
func xorAD8(gb *GB, opcode uint8) { xorA(gb, gb.fetchPC()) }
func orAD8(gb *GB, opcode uint8)  { orA(gb, gb.fetchPC()) }
func cpAD8(gb *GB, opcode uint8)  { cpA(gb, gb.fetchPC()) }

func rst(gb *GB, opcode uint8) {
	gb.cycleOamBug(regSP)
	gb.pushPC()
	gb.regs[regPC] = uint16(opcode ^ 0xC7)
}

func ret(gb *GB, opcode uint8) {
	gb.regs[regPC] = uint16(gb.popSP())
	gb.regs[regPC] |= uint16(gb.popSP()) << 8
	gb.cycleNoAccess()
}

func reti(gb *GB, opcode uint8) {
	ret(gb, opcode)
	gb.ime = true
}

func retCc(gb *GB, opcode uint8) {
	if conditionCode(gb, opcode) {
		gb.cycleNoAccess()
		ret(gb, opcode)
	} else {
		gb.cycleNoAccess()
	}
}

func callA16(gb *GB, opcode uint8) {
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	gb.cycleOamBug(regSP)
	gb.pushPC()
	gb.regs[regPC] = addr
}

func ldDa8A(gb *GB, opcode uint8) {
	temp := gb.fetchPC()
	gb.cycleWrite(0xFF00+uint16(temp), uint8(gb.regs[regAF]>>8))
}

func ldADa8(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF
	temp := gb.fetchPC()
	gb.regs[regAF] |= uint16(gb.cycleRead(0xFF00+uint16(temp))) << 8
}

func ldDcA(gb *GB, opcode uint8) {
	gb.cycleWrite(0xFF00+(gb.regs[regBC]&0xFF), uint8(gb.regs[regAF]>>8))
}

func ldADc(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF
	gb.regs[regAF] |= uint16(gb.cycleRead(0xFF00+(gb.regs[regBC]&0xFF))) << 8
}

func addSpR8(gb *GB, opcode uint8) {
	sp := gb.regs[regSP]
	offset := int16(int8(gb.fetchPC()))
	gb.cycleNoAccess()
	gb.cycleNoAccess()
	gb.regs[regSP] += uint16(offset)

	gb.regs[regAF] &= 0xFF00

	if int32(sp&0xF)+int32(offset&0xF) > 0xF {
		gb.regs[regAF] |= flagH
	}
	if int32(sp&0xFF)+int32(offset&0xFF) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func jpHl(gb *GB, opcode uint8) {
	gb.regs[regPC] = gb.regs[regHL]
}

func ldDa16A(gb *GB, opcode uint8) {
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	gb.cycleWrite(addr, uint8(gb.regs[regAF]>>8))
}

func ldADa16(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF
	addr := uint16(gb.fetchPC())
	addr |= uint16(gb.fetchPC()) << 8
	gb.regs[regAF] |= uint16(gb.cycleRead(addr)) << 8
}

func di(gb *GB, opcode uint8) {
	gb.ime = false
}

func ei(gb *GB, opcode uint8) {
	if !gb.ime && !gb.imeToggle {
		gb.imeToggle = true
	}
}

func ldHlSpR8(gb *GB, opcode uint8) {
	gb.regs[regAF] &= 0xFF00
	offset := int16(int8(gb.fetchPC()))
	gb.cycleNoAccess()
	gb.regs[regHL] = gb.regs[regSP] + uint16(offset)

	if int32(gb.regs[regSP]&0xF)+int32(offset&0xF) > 0xF {
		gb.regs[regAF] |= flagH
	}
	if int32(gb.regs[regSP]&0xFF)+int32(offset&0xFF) > 0xFF {
		gb.regs[regAF] |= flagC
	}
}

func ldSpHl(gb *GB, opcode uint8) {
	gb.regs[regSP] = gb.regs[regHL]
	gb.cycleOamBug(regHL)
}

func rlcR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	carry := value&0x80 != 0
	gb.regs[regAF] &= 0xFF00
	setSrcValue(gb, opcode, value<<1|b2u8(carry))
	if carry {
		gb.regs[regAF] |= flagC
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func rrcR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	carry := value&0x01 != 0
	gb.regs[regAF] &= 0xFF00
	value = value>>1 | b2u8(carry)<<7
	setSrcValue(gb, opcode, value)
	if carry {
		gb.regs[regAF] |= flagC
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func rlR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	carry := gb.regs[regAF]&flagC != 0
	bit7 := value&0x80 != 0

	gb.regs[regAF] &= 0xFF00
	value = value<<1 | b2u8(carry)
	setSrcValue(gb, opcode, value)
	if bit7 {
		gb.regs[regAF] |= flagC
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func rrR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	carry := gb.regs[regAF]&flagC != 0
	bit1 := value&0x1 != 0

	gb.regs[regAF] &= 0xFF00
	value = value>>1 | b2u8(carry)<<7
	setSrcValue(gb, opcode, value)
	if bit1 {
		gb.regs[regAF] |= flagC
	}
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func slaR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	carry := value&0x80 != 0
	gb.regs[regAF] &= 0xFF00
	setSrcValue(gb, opcode, value<<1)
	if carry {
		gb.regs[regAF] |= flagC
	}
	if value&0x7F == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func sraR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	bit7 := value & 0x80
	gb.regs[regAF] &= 0xFF00
	if value&1 != 0 {
		gb.regs[regAF] |= flagC
	}
	value = value>>1 | bit7
	setSrcValue(gb, opcode, value)
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func srlR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	gb.regs[regAF] &= 0xFF00
	setSrcValue(gb, opcode, value>>1)
	if value&1 != 0 {
		gb.regs[regAF] |= flagC
	}
	if value>>1 == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func swapR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	gb.regs[regAF] &= 0xFF00
	setSrcValue(gb, opcode, value>>4|value<<4)
	if value == 0 {
		gb.regs[regAF] |= flagZ
	}
}

func bitR(gb *GB, opcode uint8) {
	value := getSrcValue(gb, opcode)
	bit := uint8(1) << ((opcode >> 3) & 7)
	if opcode&0xC0 == 0x40 { /* Bit */
		gb.regs[regAF] &= 0xFF00 | flagC
		gb.regs[regAF] |= flagH
		if bit&value == 0 {
			gb.regs[regAF] |= flagZ
		}
	} else if opcode&0xC0 == 0x80 { /* res */
		setSrcValue(gb, opcode, value&^bit)
	} else if opcode&0xC0 == 0xC0 { /* set */
		setSrcValue(gb, opcode, value|bit)
	}
}

func cbPrefix(gb *GB, opcode uint8) {
	opcode = gb.fetchPC()
	switch opcode >> 3 {
	case 0:
		rlcR(gb, opcode)
	case 1:
		rrcR(gb, opcode)
	case 2:
		rlR(gb, opcode)
	case 3:
		rrR(gb, opcode)
	case 4:
		slaR(gb, opcode)
	case 5:
		sraR(gb, opcode)
	case 6:
		swapR(gb, opcode)
	case 7:
		srlR(gb, opcode)
	default:
		bitR(gb, opcode)
	}
}

type opcodeFunc func(gb *GB, opcode uint8)

var opcodes [256]opcodeFunc

func init() {
	opcodes = [256]opcodeFunc{
		nop, ldRrD16, ldDrrA, incRr, incHr, decHr, ldHrD8, rlca,
		ldDa16Sp, addHlRr, ldADrr, decRr, incLr, decLr, ldLrD8, rrca,
		stop, ldRrD16, ldDrrA, incRr, incHr, decHr, ldHrD8, rla,
		jrR8, addHlRr, ldADrr, decRr, incLr, decLr, ldLrD8, rra,
		jrCcR8, ldRrD16, ldDhliA, incRr, incHr, decHr, ldHrD8, daa,
		jrCcR8, addHlRr, ldADhli, decRr, incLr, decLr, ldLrD8, cpl,
		jrCcR8, ldRrD16, ldDhldA, incRr, incDhl, decDhl, ldDhlD8, scf,
		jrCcR8, addHlRr, ldADhld, decRr, incHr, decHr, ldHrD8, ccf,
		ldBB, ldBC, ldBD, ldBE, ldBH, ldBL, ldBDhl, ldBA,
		ldCB, nop, ldCD, ldCE, ldCH, ldCL, ldCDhl, ldCA,
		ldDB, ldDC, nop, ldDE, ldDH, ldDL, ldDDhl, ldDA,
		ldEB, ldEC, ldED, nop, ldEH, ldEL, ldEDhl, ldEA,
		ldHB, ldHC, ldHD, ldHE, nop, ldHL, ldHDhl, ldHA,
		ldLB, ldLC, ldLD, ldLE, ldLH, nop, ldLDhl, ldLA,
		ldDhlB, ldDhlC, ldDhlD, ldDhlE, ldDhlH, ldDhlL, halt, ldDhlA,
		ldAB, ldAC, ldAD, ldAE, ldAH, ldAL, ldADhl, nop,
		addAR, addAR, addAR, addAR, addAR, addAR, addAR, addAR,
		adcAR, adcAR, adcAR, adcAR, adcAR, adcAR, adcAR, adcAR,
		subAR, subAR, subAR, subAR, subAR, subAR, subAR, subAR,
		sbcAR, sbcAR, sbcAR, sbcAR, sbcAR, sbcAR, sbcAR, sbcAR,
		andAR, andAR, andAR, andAR, andAR, andAR, andAR, andAR,
		xorAR, xorAR, xorAR, xorAR, xorAR, xorAR, xorAR, xorAR,
		orAR, orAR, orAR, orAR, orAR, orAR, orAR, orAR,
		cpAR, cpAR, cpAR, cpAR, cpAR, cpAR, cpAR, cpAR,
		retCc, popRr, jpCcA16, jpA16, callCcA16, pushRr, addAD8, rst,
		retCc, ret, jpCcA16, cbPrefix, callCcA16, callA16, adcAD8, rst,
		retCc, popRr, jpCcA16, ill, callCcA16, pushRr, subAD8, rst,
		retCc, reti, jpCcA16, ill, callCcA16, ill, sbcAD8, rst,
		ldDa8A, popRr, ldDcA, ill, ill, pushRr, andAD8, rst,
		addSpR8, jpHl, ldDa16A, ill, ill, ill, xorAD8, rst,
		ldADa8, popRr, ldADc, di, ill, pushRr, orAD8, rst,
		ldHlSpR8, ldSpHl, ldADa16, ei, ill, ill, cpAD8, rst,
	}
}

// cpuRun is GB_cpu_run.
func (gb *GB) cpuRun() {
	if gb.stopped {
		gb.timingSync()
		gb.advanceCycles(4)
		if gb.io[ioJOYP]&0x30 != 0x30 {
			gb.joypAccessed = true
		}
		if gb.io[ioJOYP]&0xF != 0xF {
			gb.leaveStopMode()
			gb.advanceCycles(8)
		}
		return
	}

	if gb.interruptEnable&0x10 != 0 && (gb.ime || gb.halted) {
		gb.timingSync()
	}

	if gb.halted && !gb.isCGB && !gb.justHalted {
		gb.advanceCycles(2)
	}

	interruptQueue := gb.interruptEnable & gb.io[ioIF] & 0x1F

	if gb.halted {
		if gb.isCGB || gb.justHalted {
			gb.advanceCycles(4)
		} else {
			gb.advanceCycles(2)
		}
	}
	gb.justHalted = false

	effectiveIme := gb.ime
	if gb.imeToggle {
		gb.ime = !gb.ime
		gb.imeToggle = false
	}

	if gb.halted && !effectiveIme && interruptQueue != 0 {
		gb.halted = false
		if gb.hdmaOnHblank && gb.io[ioSTAT]&3 == 0 && gb.allowHdmaOnWake {
			gb.hdmaOn = true
		}
		gb.dmaCycles = 4
		gb.dmaRun()
		gb.speedSwitchHaltCountdown = 0
	} else if effectiveIme && interruptQueue != 0 {
		gb.halted = false
		if gb.hdmaOnHblank && gb.io[ioSTAT]&3 == 0 && gb.allowHdmaOnWake {
			gb.hdmaOn = true
		}
		gb.dmaCycles = 4
		gb.dmaRun()
		gb.speedSwitchHaltCountdown = 0

		gb.fetchPC()
		gb.cycleOamBug(regPC)
		gb.regs[regPC]--
		gb.triggerOamBug(gb.regs[regSP])
		gb.cycleNoAccess()

		gb.regs[regSP]--
		gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[regPC]>>8))
		interruptQueue = gb.interruptEnable

		if gb.regs[regSP] == ioIF+0xFF00+1 {
			gb.regs[regSP]--
			interruptQueue &= gb.cycleWriteIF(uint8(gb.regs[regPC]))
		} else {
			gb.regs[regSP]--
			gb.cycleWrite(gb.regs[regSP], uint8(gb.regs[regPC]))
			interruptQueue &= gb.io[ioIF] & 0x1F
		}

		if interruptQueue != 0 {
			interruptBit := uint8(0)
			for interruptQueue&1 == 0 {
				interruptQueue >>= 1
				interruptBit++
			}
			gb.pendingCycles -= 2
			gb.flushPendingCycles()
			gb.pendingCycles = 2
			gb.io[ioIF] &^= 1 << interruptBit
			gb.regs[regPC] = uint16(interruptBit)*8 + 0x40
		} else {
			gb.regs[regPC] = 0
		}
		gb.ime = false
	} else if !gb.halted {
		opcode := gb.fetchPC()
		if gb.hdmaOn {
			gb.hdmaRun()
		}
		if gb.executionCallback != nil {
			gb.executionCallback(gb.regs[regPC]-1, opcode)
		}
		if gb.haltBug {
			gb.regs[regPC]--
			gb.haltBug = false
		}
		opcodes[opcode](gb, opcode)
	}

	gb.flushPendingCycles()
}
