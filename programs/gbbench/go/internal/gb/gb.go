// Package gb is a Go translation of SameBoy's emulation core (commit ea667ad)
// for the DMG-B and CGB-E models, as used by gbbench.
package gb

import "errors"

// Models (GB_model_t values).
const (
	ModelDMGB uint32 = 0x002
	modelSGB  uint32 = 0x004
	modelMGB  uint32 = 0x100
	modelCGB0 uint32 = 0x200
	modelCGBA uint32 = 0x201
	modelCGBB uint32 = 0x202
	modelCGBC uint32 = 0x203
	modelCGBD uint32 = 0x204
	ModelCGBE uint32 = 0x205

	modelFamilyMask = 0xF00
	modelDMGFamily  = 0x000
	modelNoSFCBit   = 0x80
)

// Vblank types (GB_vblank_type_t).
const (
	VblankNormal     = 0
	VblankLCDOff     = 1
	VblankArtificial = 2
	VblankRepeat     = 3
	VblankSkipped    = 4
)

const (
	lcdcPeriod   = 70224
	cpuFrequency = 0x400000
)

// Register indices into regs.
const (
	regAF = iota
	regBC
	regDE
	regHL
	regSP
	regPC
)

const (
	flagC = 0x10
	flagH = 0x20
	flagN = 0x40
	flagZ = 0x80
)

const (
	lcdcBgEn      = 1
	lcdcObjEn     = 2
	lcdcObjSize   = 4
	lcdcBgMap     = 8
	lcdcTileSel   = 0x10
	lcdcWinEnable = 0x20
	lcdcWinMap    = 0x40
	lcdcEnable    = 0x80
)

// IO register offsets.
const (
	ioJOYP     = 0x00
	ioSB       = 0x01
	ioSC       = 0x02
	ioDIV      = 0x04
	ioTIMA     = 0x05
	ioTMA      = 0x06
	ioTAC      = 0x07
	ioIF       = 0x0F
	ioNR10     = 0x10
	ioNR11     = 0x11
	ioNR12     = 0x12
	ioNR13     = 0x13
	ioNR14     = 0x14
	ioNR21     = 0x16
	ioNR22     = 0x17
	ioNR23     = 0x18
	ioNR24     = 0x19
	ioNR30     = 0x1A
	ioNR31     = 0x1B
	ioNR32     = 0x1C
	ioNR33     = 0x1D
	ioNR34     = 0x1E
	ioNR41     = 0x20
	ioNR42     = 0x21
	ioNR43     = 0x22
	ioNR44     = 0x23
	ioNR50     = 0x24
	ioNR51     = 0x25
	ioNR52     = 0x26
	ioWavStart = 0x30
	ioWavEnd   = 0x3F
	ioLCDC     = 0x40
	ioSTAT     = 0x41
	ioSCY      = 0x42
	ioSCX      = 0x43
	ioLY       = 0x44
	ioLYC      = 0x45
	ioDMA      = 0x46
	ioBGP      = 0x47
	ioOBP0     = 0x48
	ioOBP1     = 0x49
	ioWY       = 0x4A
	ioWX       = 0x4B
	ioKEY0     = 0x4C
	ioKEY1     = 0x4D
	ioVBK      = 0x4F
	ioBANK     = 0x50
	ioHDMA1    = 0x51
	ioHDMA2    = 0x52
	ioHDMA3    = 0x53
	ioHDMA4    = 0x54
	ioHDMA5    = 0x55
	ioRP       = 0x56
	ioBGPI     = 0x68
	ioBGPD     = 0x69
	ioOBPI     = 0x6A
	ioOBPD     = 0x6B
	ioOPRI     = 0x6C
	ioSVBK     = 0x70
	ioPSM      = 0x71
	ioPSWX     = 0x72
	ioPSWY     = 0x73
	ioPSW      = 0x74
	ioPGB      = 0x75
	ioPCM12    = 0x76
	ioPCM34    = 0x77
)

const (
	timaRunning   = 0
	timaReloading = 1
	timaReloaded  = 2
)

const (
	frameskipLCDTurnedOn      = 0
	frameskipFirstFrameRender = 1
)

const (
	objectPriorityX     = 0
	objectPriorityIndex = 1
)

const keyMax = 8

// Sample is one stereo output sample (GB_sample_t).
type Sample struct {
	Left, Right int16
}

func (s Sample) packed() uint32 { return uint32(uint16(s.Left)) | uint32(uint16(s.Right))<<16 }

// unsaved holds GB_SECTION(unsaved): it survives GB_reset.
type unsaved struct {
	rom        []byte
	romSize    uint32
	cart       *cartridge
	mbc1Wiring int
	isMbc30    bool

	pendingCycles uint32

	ram    []byte
	vram   []byte
	mbcRam []byte

	screen          []uint32
	bgPalRGB        [0x20]uint32
	objPalRGB       [0x20]uint32
	keys            [keyMax]bool
	fauxAnalogTicks uint8

	joypAccessed         bool
	illegalInputsAllowed bool
	noBouncingEmulation  bool
	joypadIsStable       bool
	inputsChanged        bool

	cyclesSinceLastSync   uint64
	clockRate             uint32
	unmultipliedClockRate uint32
	dataBusDecay          uint32

	apuOutput apuOutput

	rgbEncode         func(r, g, b uint8) uint32
	vblankCallback    func(typ int)
	executionCallback func(addr uint16, opcode uint8)

	turbo             bool
	turboDontSkip     bool
	bootRom           [0x900]uint8
	vblankJustOccured bool
	cyclesSinceRun    uint32
	clockMultiplier   float64

	wxJustChanged        bool
	tileSelGlitch        bool
	disableOamCorruption bool
	inDmaRead            bool
	hdmaInProgress       bool
	returnedOpenBus      bool
	addrForHdmaConflict  uint16
	duringDivWrite       bool
}

// GB is GB_gameboy_t, limited to the state the DMG-B/CGB-E paths use.
type GB struct {
	// core_state
	regs                  [6]uint16
	ime                   bool
	interruptEnable       uint8
	cgbRamBank            uint8
	model                 uint32
	isCGB                 bool
	cgbMode               bool
	cgbDoubleSpeed        bool
	halted                bool
	stopped               bool
	bootRomFinished       bool
	imeToggle             bool
	haltBug               bool
	justHalted            bool
	infraredInput         bool
	extraOam              [0x60]uint8
	ramSize               uint32
	irWarmup              int32
	effectiveIrInput      bool
	addressBus            uint16
	dataBus               uint8
	dataBusDecayCountdown uint32
	irDecay               int32

	// dma
	hdmaOn                 bool
	hdmaOnHblank           bool
	hdmaStepsLeft          uint8
	hdmaCurrentSrc         uint16
	hdmaCurrentDest        uint16
	dmaCurrentDest         uint8
	lastDmaRead            uint8
	dmaCurrentSrc          uint16
	dmaCycles              uint16
	dmaCyclesModulo        int8
	dmaPpuVramConflict     bool
	dmaPpuVramConflictAddr uint16
	allowHdmaOnWake        bool
	dmaRestarting          bool

	// mbc
	mbcRomBank      uint16
	mbcRom0Bank     uint16
	mbcRamBank      uint8
	mbcRamSize      uint32
	mbcRamEnable    bool
	mbc1BankLow     uint8 // :5
	mbc1BankHigh    uint8 // :2
	mbc1Mode        uint8 // :1
	mbc2RomBank     uint8 // :4
	mbc3RomBank     uint8
	mbc3RamBank     uint8 // :3
	mbc3RtcMapped   bool
	mbc5RomBankLow  uint8
	mbc5RomBankHigh uint8 // :1
	mbc5RamBank     uint8 // :4
	rumbleStrength  uint8
	cartIr          bool

	// hram
	hram [0x7F]uint8
	io   [0x80]uint8

	// timing
	displayCycles              int32
	displayState               int32
	divCycles                  int32
	divState                   int32
	divCounter                 uint16
	timaReloadState            uint8
	serialMasterClock          bool
	serialMask                 uint8
	doubleSpeedAlignment       uint8
	serialCount                uint8
	speedSwitchHaltCountdown   int32
	speedSwitchCountdown       uint8
	speedSwitchFreeze          uint8
	cyclesSinceVblankCallback  uint32
	lcdDisabledOutsideOfVblank bool
	mode3BatchingLength        uint16
	joypSwitchingDelay         uint8
	joypSwitchValue            uint8
	keyBounceTiming            [keyMax]uint16

	// apu
	apu apuState

	// video
	cgbVramBank                       bool
	oam                               [0xA0]uint8
	bgPalData                         [0x40]uint8
	objPalData                        [0x40]uint8
	positionInLine                    uint8
	statInterruptLine                 bool
	windowY                           uint8
	frameSkipState                    uint8
	oamReadBlocked                    bool
	vramReadBlocked                   bool
	oamWriteBlocked                   bool
	vramWriteBlocked                  bool
	currentLine                       uint8
	lyForComparison                   uint16
	bgFifo, oamFifo                   fifo
	fetcherY                          uint8
	cyclesForLine                     uint16
	currentTile                       uint8
	currentTileAttributes             uint8
	currentTileData                   [2]uint8
	fetcherState                      uint8
	windowIsBeingFetched              bool
	wxTriggered                       bool
	visibleObjs                       [10]uint8
	objectsX                          [10]uint8
	objectsY                          [10]uint8
	objectTileData                    [2]uint8
	mode2YBus                         uint8
	mode2XBus                         uint8 // union with object_flags
	nVisibleObjs                      uint8
	origNVisibleObjs                  uint8
	oamSearchIndex                    uint8
	accessedOamRow                    uint8
	modeForInterrupt                  uint8
	lycInterruptLine                  bool
	cgbPalettesBlocked                bool
	currentLcdLine                    uint8
	objectPriority                    uint8
	oamPpuBlocked                     bool
	vramPpuBlocked                    bool
	cgbPalettesPpuBlocked             bool
	objectFetchAborted                bool
	duringObjectFetch                 bool
	objectLowLineAddress              uint16
	wyTriggered                       bool
	windowTileX                       uint8
	lcdX                              uint8
	isOddFrame                        bool
	lastTileDataAddress               uint16
	lastTileIndexAddress              uint16
	dataForSelGlitch                  uint8
	delayedGlitchHblankInterrupt      bool
	frameRepeatCountdown              uint32
	disableWindowPixelInsertionGlitch bool
	insertBgPixel                     bool
	cpuVramBus                        uint8
	frameParityTicks                  uint32
	lastTileset                       bool
	cgbWxGlitch                       bool
	lineHasFractionalScrolling        bool
	wyCheckModulo                     uint8
	wyCheckScheduled                  bool
	wyJustChecked                     bool
	wx166InterruptGlitch              bool

	unsaved
}

func b2u8(b bool) uint8 {
	if b {
		return 1
	}
	return 0
}

// New is GB_init.
func New(model uint32) *GB {
	gb := &GB{}
	gb.model = model
	gb.isCGB = model >= modelCGB0
	if gb.isCGB {
		gb.ramSize = 0x1000 * 8
		gb.ram = make([]byte, gb.ramSize)
		gb.vram = make([]byte, 0x2000*2)
	} else {
		gb.ramSize = 0x2000
		gb.ram = make([]byte, gb.ramSize)
		gb.vram = make([]byte, 0x2000)
	}
	gb.cart = &cartDefs[0]
	gb.clockMultiplier = 1.0
	gb.apuOutput.maxCyclesPerSample = 0x400
	gb.dataBusDecay = 12
	gb.Reset()
	return gb
}

// Reset is GB_reset (GB_reset_internal with quick == false).
func (gb *GB) Reset() {
	mbcRamSize := gb.mbcRamSize
	model := gb.model
	gb.updateClockRate()
	u := gb.unsaved
	*gb = GB{}
	gb.unsaved = u
	gb.model = model
	gb.isCGB = model >= modelCGB0

	gb.resetMBC()

	gb.cgbRamBank = 1
	gb.io[ioJOYP] = 0xCF
	gb.mbcRamSize = mbcRamSize
	if gb.isCGB {
		gb.ramSize = 0x1000 * 8
		clear(gb.vram)
		gb.cgbMode = true
		gb.objectPriority = objectPriorityIndex
	} else {
		gb.ramSize = 0x2000
		clear(gb.vram)
		gb.objectPriority = objectPriorityX
		gb.updateDMGPalette()
	}

	gb.serialMask = 0x80
	gb.io[ioSC] = 0x7E
	gb.accessedOamRow = 0xFF
	gb.dmaCurrentDest = 0xA1

	gb.setInternalDivCounter(8)
	gb.isOddFrame = gb.model > ModelCGBE

	gb.resetRAM()
	if gb.isCGB {
		gb.io[ioDMA], gb.io[ioOBP0], gb.io[ioOBP1] = 0, 0, 0
	} else {
		gb.io[ioDMA], gb.io[ioOBP0], gb.io[ioOBP1] = 0xFF, 0xFF, 0xFF
	}
	gb.apu.apuCyclesIn2MHz = true
}

// gbRandom is GB_random with GB_random_set_enabled(false): always 0.
func gbRandom() uint8 { return 0 }

func (gb *GB) resetRAM() {
	switch gb.model {
	case ModelCGBE:
		for i := uint32(0); i < gb.ramSize; i++ {
			gb.ram[i] = gbRandom()
		}
	case ModelDMGB:
		for i := uint32(0); i < gb.ramSize; i++ {
			gb.ram[i] = gbRandom()
			if i&0x100 != 0 {
				gb.ram[i] &= gbRandom()
			} else {
				gb.ram[i] |= gbRandom()
			}
		}
	}

	switch gb.model {
	case ModelCGBE:
		for i := range gb.hram {
			gb.hram[i] = gbRandom()
		}
	case ModelDMGB:
		for i := range gb.hram {
			if i&1 != 0 {
				gb.hram[i] = gbRandom() | gbRandom() | gbRandom()
			} else {
				gb.hram[i] = gbRandom() & gbRandom() & gbRandom()
			}
		}
	}

	if gb.model == ModelDMGB {
		for i := range gb.oam {
			if i&2 != 0 {
				gb.oam[i] = gbRandom() & gbRandom() & gbRandom()
			} else {
				gb.oam[i] = gbRandom() | gbRandom() | gbRandom()
			}
		}
		for i := 0; i < ioWavEnd-ioWavStart; i++ {
			if i&1 != 0 {
				gb.io[ioWavStart+i] = gbRandom() & gbRandom() & gbRandom()
			} else {
				gb.io[ioWavStart+i] = gbRandom() | gbRandom() | gbRandom()
			}
		}
	}

	for i := range gb.extraOam {
		gb.extraOam[i] = gbRandom()
	}

	if gb.isCGB {
		for i := 0; i < 64; i++ {
			gb.bgPalData[i] = gbRandom()
			gb.objPalData[i] = gbRandom()
		}
		for i := 0; i < 32; i++ {
			gb.paletteChanged(true, uint8(i*2))
			gb.paletteChanged(false, uint8(i*2))
		}
	}

	if !gb.cart.hasBattery {
		for i := uint32(0); i < gb.mbcRamSize && i < uint32(len(gb.mbcRam)); i++ {
			gb.mbcRam[i] = 0xFF
		}
	}
}

func (gb *GB) updateClockRate() {
	gb.unmultipliedClockRate = cpuFrequency
	gb.clockRate = uint32(float64(gb.unmultipliedClockRate) * gb.clockMultiplier)
	gb.SetSampleRate(gb.apuOutput.sampleRate)
}

// LoadBootROM is GB_load_boot_rom_from_buffer.
func (gb *GB) LoadBootROM(buf []byte) {
	for i := range gb.bootRom {
		gb.bootRom[i] = 0xFF
	}
	copy(gb.bootRom[:], buf)
}

func roundedROMSize(size uint32) uint32 {
	size = (size + 0x3FFF) &^ 0x3FFF
	for size&(size-1) != 0 {
		size |= size >> 1
		size++
	}
	if size < 0x8000 {
		size = 0x8000
	}
	return size
}

// LoadROM is GB_load_rom_from_buffer.
func (gb *GB) LoadROM(buf []byte) error {
	gb.romSize = roundedROMSize(uint32(len(buf)))
	gb.rom = make([]byte, gb.romSize)
	for i := range gb.rom {
		gb.rom[i] = 0xFF
	}
	copy(gb.rom, buf)
	return gb.configureCart()
}

var errUnsupportedCart = errors.New("unsupported cartridge type")

// Run is GB_run: one CPU step; returns the time passed in 8 MHz ticks.
func (gb *GB) Run() uint32 {
	gb.vblankJustOccured = false
	gb.cyclesSinceRun = 0
	gb.cpuRun()
	if gb.vblankJustOccured {
		gb.updateFauxAnalog()
	}
	if gb.io[ioIF]&0x10 == 0 && gb.io[ioJOYP]&0x30 != 0x30 {
		gb.joypAccessed = true
	}
	return gb.cyclesSinceRun
}

// SetPixelsOutput is GB_set_pixels_output.
func (gb *GB) SetPixelsOutput(p []uint32) { gb.screen = p }

// SetRGBEncodeCallback is GB_set_rgb_encode_callback.
func (gb *GB) SetRGBEncodeCallback(f func(r, g, b uint8) uint32) {
	gb.rgbEncode = f
	gb.updateDMGPalette()
	for i := 0; i < 32; i++ {
		gb.paletteChanged(true, uint8(i*2))
		gb.paletteChanged(false, uint8(i*2))
	}
}

// SetVblankCallback is GB_set_vblank_callback.
func (gb *GB) SetVblankCallback(f func(typ int)) { gb.vblankCallback = f }

// SetExecutionCallback is GB_set_execution_callback.
func (gb *GB) SetExecutionCallback(f func(addr uint16, opcode uint8)) { gb.executionCallback = f }

// SetColorCorrectionCurves is GB_set_color_correction_mode(GB_COLOR_CORRECTION_CORRECT_CURVES),
// the only mode this port implements.
func (gb *GB) SetColorCorrectionCurves() {
	if gb.isCGB {
		for i := 0; i < 32; i++ {
			gb.paletteChanged(false, uint8(i*2))
			gb.paletteChanged(true, uint8(i*2))
		}
	}
}

// SetEmulateJoypadBouncing is GB_set_emulate_joypad_bouncing.
func (gb *GB) SetEmulateJoypadBouncing(emulate bool) { gb.noBouncingEmulation = !emulate }

// SetTurbo sets gb->turbo and gb->turbo_dont_skip.
func (gb *GB) SetTurbo(on, dontSkip bool) {
	gb.turbo = on
	gb.turboDontSkip = dontSkip
}

// Registers returns af, bc, de, hl, sp, pc.
func (gb *GB) Registers() (af, bc, de, hl, sp, pc uint16) {
	return gb.regs[regAF], gb.regs[regBC], gb.regs[regDE], gb.regs[regHL], gb.regs[regSP], gb.regs[regPC]
}

// LY returns io_registers[GB_IO_LY].
func (gb *GB) LY() uint8 { return gb.io[ioLY] }

// DivCounter returns div_counter.
func (gb *GB) DivCounter() uint16 { return gb.divCounter }

// IME returns ime.
func (gb *GB) IME() bool { return gb.ime }

// timingSync is GB_timing_sync built with GB_DISABLE_TIMEKEEPING.
func (gb *GB) timingSync() {
	if gb.cyclesSinceLastSync < lcdcPeriod/3 {
		return
	}
	gb.cyclesSinceLastSync = 0
}

// timingSyncTurbo is GB_timing_sync_turbo built with GB_DISABLE_TIMEKEEPING.
func (gb *GB) timingSyncTurbo() bool { return false }
