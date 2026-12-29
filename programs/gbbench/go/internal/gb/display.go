package gb

const (
	mode2Length  = 80
	lineLength   = 456
	lines        = 144
	width        = 160
	virtualLines = lcdcPeriod / lineLength // 154
)

// GB_PALETTE_GREY.
var paletteGrey = [5][3]uint8{{0x00, 0x00, 0x00}, {0x55, 0x55, 0x55}, {0xAA, 0xAA, 0xAA}, {0xFF, 0xFF, 0xFF}, {0xFF, 0xFF, 0xFF}}

// updateDMGPalette is GB_update_dmg_palette with the default (grey) palette.
func (gb *GB) updateDMGPalette() {
	p := &paletteGrey
	if gb.rgbEncode != nil && !gb.isCGB {
		c := gb.rgbEncode(p[3][0], p[3][1], p[3][2])
		gb.objPalRGB[4], gb.objPalRGB[0], gb.bgPalRGB[0] = c, c, c
		c = gb.rgbEncode(p[2][0], p[2][1], p[2][2])
		gb.objPalRGB[5], gb.objPalRGB[1], gb.bgPalRGB[1] = c, c, c
		c = gb.rgbEncode(p[1][0], p[1][1], p[1][2])
		gb.objPalRGB[6], gb.objPalRGB[2], gb.bgPalRGB[2] = c, c, c
		c = gb.rgbEncode(p[0][0], p[0][1], p[0][2])
		gb.objPalRGB[7], gb.objPalRGB[3], gb.bgPalRGB[3] = c, c, c
		gb.bgPalRGB[4] = gb.rgbEncode(p[4][0], p[4][1], p[4][2])
	}
}

// fifo types (GB_fifo_item_t / GB_fifo_t).
const fifoLength = 8

type fifoItem struct {
	pixel      uint8
	palette    uint8
	priority   uint8
	bgPriority bool
}

type fifo struct {
	fifo    [fifoLength]fifoItem
	readEnd uint8
	size    uint8
}

func (f *fifo) clear() {
	f.readEnd = 0
	f.size = 0
}

func (f *fifo) pop() fifoItem {
	ret := f.fifo[f.readEnd]
	f.readEnd++
	f.readEnd &= fifoLength - 1
	f.size--
	return ret
}

func (f *fifo) pushBgRow(lower, upper, palette uint8, bgPriority, flipX bool) {
	f.size = 8
	if !flipX {
		for i := 0; i < 8; i++ {
			f.fifo[i] = fifoItem{(lower >> 7) | ((upper >> 7) << 1), palette, 0, bgPriority}
			lower <<= 1
			upper <<= 1
		}
	} else {
		for i := 0; i < 8; i++ {
			f.fifo[i] = fifoItem{(lower & 1) | ((upper & 1) << 1), palette, 0, bgPriority}
			lower >>= 1
			upper >>= 1
		}
	}
}

func (f *fifo) overlayObjectRow(lower, upper, palette uint8, bgPriority bool, priority uint8, flipX bool) {
	for f.size < fifoLength {
		f.fifo[(f.readEnd+f.size)&(fifoLength-1)] = fifoItem{}
		f.size++
	}
	flipXor := uint8(7)
	if flipX {
		flipXor = 0
	}
	for i := uint8(8); i > 0; {
		i--
		pixel := (lower >> 7) | ((upper >> 7) << 1)
		target := &f.fifo[(f.readEnd+(i^flipXor))&(fifoLength-1)]
		if pixel != 0 && (target.pixel == 0 || target.priority > priority) {
			target.pixel = pixel
			target.palette = palette
			target.bgPriority = bgPriority
			target.priority = priority
		}
		lower <<= 1
		upper <<= 1
	}
}

// displayVblank is GB_display_vblank (no SGB, no border, turbo without skipping).
func (gb *GB) displayVblank(typ int) {
	gb.vblankJustOccured = true
	gb.cyclesSinceVblankCallback = 0
	gb.lcdDisabledOutsideOfVblank = false

	if gb.turbo {
		if gb.timingSyncTurbo() {
			return
		}
	}

	if gb.isCGB && typ == VblankNormal && gb.frameRepeatCountdown > 0 && gb.frameSkipState == frameskipLCDTurnedOn {
		if gb.vblankCallback != nil {
			gb.vblankCallback(VblankRepeat)
		}
		gb.timingSync()
		return
	}

	isPpuStopped := !gb.isCGB && gb.stopped && gb.io[ioLCDC]&lcdcEnable != 0

	if (gb.io[ioLCDC]&lcdcEnable == 0 || isPpuStopped) || gb.frameSkipState == frameskipLCDTurnedOn {
		var color uint32
		if gb.isCGB {
			color = gb.convertRGB15(0x7FFF)
		} else if isPpuStopped {
			color = gb.bgPalRGB[0]
		} else {
			color = gb.bgPalRGB[4]
		}
		for i := 0; i < width*lines; i++ {
			gb.screen[i] = color
		}
	}

	if gb.vblankCallback != nil {
		gb.vblankCallback(typ)
	}
	gb.timingSync()
}

var curveTable = [32]uint8{0, 6, 12, 20, 28, 36, 45, 56, 66, 76, 88, 100, 113, 125, 137, 149, 161, 172, 182, 192, 202, 210, 218, 225, 232, 238, 243, 247, 250, 252, 254, 255}

// convertRGB15 is GB_convert_rgb15 for GB_COLOR_CORRECTION_CORRECT_CURVES on
// CGB-E with no light temperature (the only configuration gbrun uses).
func (gb *GB) convertRGB15(color uint16) uint32 {
	r := uint8(color & 0x1F)
	g := uint8((color >> 5) & 0x1F)
	b := uint8((color >> 10) & 0x1F)
	return gb.rgbEncode(curveTable[r], curveTable[g], curveTable[b])
}

// paletteChanged is GB_palette_changed.
func (gb *GB) paletteChanged(background bool, index uint8) {
	if gb.rgbEncode == nil || !gb.isCGB {
		return
	}
	data := &gb.objPalData
	if background {
		data = &gb.bgPalData
	}
	color := uint16(data[index&^1]) | uint16(data[index|1])<<8
	if background {
		gb.bgPalRGB[index/2] = gb.convertRGB15(color)
	} else {
		gb.objPalRGB[index/2] = gb.convertRGB15(color)
	}
}

func (gb *GB) wyCheck() {
	if gb.io[ioLCDC]&lcdcEnable == 0 {
		return
	}
	comparison := gb.currentLine
	if (!gb.isCGB || gb.cgbDoubleSpeed) && gb.lyForComparison != 0xFF {
		comparison = uint8(gb.lyForComparison)
	}
	if gb.io[ioLCDC]&lcdcWinEnable != 0 && gb.io[ioWY] == comparison {
		gb.wyTriggered = true
	}
}

// statUpdate is GB_STAT_update.
func (gb *GB) statUpdate() {
	if gb.io[ioLCDC]&lcdcEnable == 0 {
		return
	}
	if gb.isDmaActive() && gb.io[ioSTAT]&3 == 2 {
		gb.io[ioSTAT] &^= 3
	}
	previousInterruptLine := gb.statInterruptLine
	if gb.lyForComparison != 0xFFFF || (gb.model <= modelCGBC && !gb.cgbDoubleSpeed) {
		if gb.lyForComparison == uint16(gb.io[ioLYC]) {
			gb.lycInterruptLine = true
			gb.io[ioSTAT] |= 4
		} else {
			if gb.lyForComparison != 0xFFFF {
				gb.lycInterruptLine = false
			}
			gb.io[ioSTAT] &^= 4
		}
	}
	switch gb.modeForInterrupt {
	case 0:
		gb.statInterruptLine = gb.io[ioSTAT]&8 != 0
	case 1:
		gb.statInterruptLine = gb.io[ioSTAT]&0x10 != 0
	case 2:
		gb.statInterruptLine = gb.io[ioSTAT]&0x20 != 0
	default:
		gb.statInterruptLine = false
	}
	if gb.io[ioSTAT]&0x40 != 0 && gb.lycInterruptLine {
		gb.statInterruptLine = true
	}
	if gb.statInterruptLine && !previousInterruptLine {
		gb.io[ioIF] |= 2
	}
}

// lcdOff is GB_lcd_off.
func (gb *GB) lcdOff() {
	gb.cyclesForLine = 0
	gb.displayState = 0
	gb.displayCycles = 0
	if gb.hdmaOnHblank && gb.io[ioSTAT]&3 != 0 {
		gb.hdmaOn = true
	}
	gb.io[ioLY] = 0
	gb.io[ioSTAT] &^= 3
	gb.oamReadBlocked = false
	gb.vramReadBlocked = false
	gb.oamWriteBlocked = false
	gb.vramWriteBlocked = false
	gb.cgbPalettesBlocked = false
	gb.currentLine = 0
	gb.lyForComparison = 0
	gb.accessedOamRow = 0xFF
	gb.wyTriggered = false
}

func (gb *GB) ppuOamRead(addr uint8) uint8 {
	if gb.oamPpuBlocked {
		return 0xFF
	}
	if gb.dmaCurrentDest <= 0xA0 && gb.dmaCurrentDest > 0 {
		if gb.hdmaInProgress {
			return gb.readOAM(uint8((gb.hdmaCurrentSrc &^ 1) | uint16(addr&1)))
		}
		if gb.dmaCurrentDest != 0xA0 {
			return gb.oam[(gb.dmaCurrentDest&^1)|(addr&1)]
		}
	}
	return gb.oam[addr]
}

func (gb *GB) addObjectFromIndex(index uint8) {
	if !gb.isDmaActive() || gb.halted || gb.stopped {
		gb.mode2YBus = gb.ppuOamRead(index * 4)
		gb.mode2XBus = gb.ppuOamRead(index*4 + 1)
	}
	if gb.nVisibleObjs == 10 {
		return
	}
	if gb.isDmaActive() && (gb.halted || gb.stopped) {
		if gb.model < ModelCGBE {
			return
		}
	}
	if gb.oamPpuBlocked {
		return
	}
	height16 := gb.io[ioLCDC]&lcdcObjSize != 0
	y := int(gb.mode2YBus) - 16
	h := 8
	if height16 {
		h = 16
	}
	if y <= int(gb.currentLine) && y+h > int(gb.currentLine) {
		j := uint8(0)
		for ; j < gb.nVisibleObjs; j++ {
			if gb.objectsX[j] <= gb.mode2XBus {
				break
			}
		}
		n := gb.nVisibleObjs
		copy(gb.visibleObjs[j+1:n+1], gb.visibleObjs[j:n])
		copy(gb.objectsX[j+1:n+1], gb.objectsX[j:n])
		copy(gb.objectsY[j+1:n+1], gb.objectsY[j:n])
		gb.visibleObjs[j] = index
		gb.objectsX[j] = gb.mode2XBus
		gb.objectsY[j] = gb.mode2YBus
		gb.nVisibleObjs++
	}
}

func (gb *GB) renderPixelIfPossible() {
	var fifoItem, oamFifoItem fifoItem
	drawOam := false
	bgEnabled := true

	if gb.nVisibleObjs != 0 &&
		(gb.io[ioLCDC]&lcdcObjEn != 0 || gb.isCGB) &&
		gb.objectsX[gb.nVisibleObjs-1] == 0 {
		return
	}
	if gb.bgFifo.size == 0 {
		return
	}
	if gb.insertBgPixel {
		gb.insertBgPixel = false
	} else {
		fifoItem = gb.bgFifo.pop()
	}
	bgPriority := fifoItem.bgPriority

	if gb.oamFifo.size != 0 {
		oamFifoItem = gb.oamFifo.pop()
		if oamFifoItem.pixel != 0 && gb.io[ioLCDC]&lcdcObjEn != 0 {
			drawOam = true
			bgPriority = bgPriority || oamFifoItem.bgPriority
		}
	}

	if uint8(gb.positionInLine+16) < 8 {
		if gb.positionInLine == 0xEF { // -17
			gb.positionInLine = 0xF0 // -16
		} else if gb.positionInLine&7 == gb.io[ioSCX]&7 {
			gb.positionInLine = 0xF8 // -8
		} else if gb.windowIsBeingFetched && gb.positionInLine&7 == 6 && gb.io[ioSCX]&7 == 7 {
			gb.positionInLine = 0xF8
		} else if gb.positionInLine == 0xF7 { // -9
			gb.positionInLine = 0xF0
			return
		} else {
			gb.lineHasFractionalScrolling = true
		}
	}

	gb.windowIsBeingFetched = false

	if gb.positionInLine >= 160 {
		gb.positionInLine++
		return
	}

	if gb.io[ioLCDC]&lcdcBgEn == 0 {
		if gb.cgbMode {
			bgPriority = false
		} else {
			bgEnabled = false
		}
	}

	dest := int(gb.lcdX) + int(gb.currentLine)*width
	{
		var pixel uint8
		if bgEnabled {
			pixel = fifoItem.pixel
		}
		if pixel != 0 && bgPriority {
			drawOam = false
		}
		if !gb.cgbMode {
			pixel = (gb.io[ioBGP] >> (pixel << 1)) & 3
		}
		if gb.cgbPalettesPpuBlocked {
			gb.screen[dest] = gb.rgbEncode(0, 0, 0)
		} else {
			gb.screen[dest] = gb.bgPalRGB[fifoItem.palette*4+pixel]
		}
	}
	if drawOam {
		pixel := oamFifoItem.pixel
		if !gb.cgbMode {
			reg := uint8(ioOBP0)
			if oamFifoItem.palette != 0 {
				reg = ioOBP1
			}
			pixel = (gb.io[reg] >> (pixel << 1)) & 3
		}
		if gb.cgbPalettesPpuBlocked {
			gb.screen[dest] = gb.rgbEncode(0, 0, 0)
		} else {
			gb.screen[dest] = gb.objPalRGB[oamFifoItem.palette*4+pixel]
		}
	}
	gb.positionInLine++
	gb.lcdX++
}

func (gb *GB) dmaSync(cycles *uint32) {
	if gb.isDmaActive() {
		offset := *cycles - uint32(gb.displayCycles)
		if offset != 0 {
			*cycles = uint32(gb.displayCycles)
			if !gb.cgbDoubleSpeed {
				offset >>= 1
			}
			old := uint32(gb.dmaCycles)
			gb.dmaCycles = uint16(offset)
			gb.dmaRun()
			gb.dmaCycles = uint16(old - offset)
		}
	}
}

func (gb *GB) fetcherYValue() uint8 {
	if gb.wxTriggered {
		return gb.windowY
	}
	return gb.currentLine + gb.io[ioSCY]
}

func (gb *GB) ppuVramRead(addr uint16) uint8 {
	if gb.vramPpuBlocked {
		return 0xFF
	}
	if gb.hdmaInProgress {
		gb.addrForHdmaConflict = addr
		return 0
	} else if gb.dmaCurrentDest <= 0xA0 && gb.dmaCurrentDest > 0 && gb.dmaCurrentSrc&0xE000 == 0x8000 {
		offset := uint16(1)
		if gb.halted || gb.stopped {
			offset = 0
		}
		if gb.isCGB {
			if gb.dmaPpuVramConflict {
				addr = (gb.dmaPpuVramConflictAddr & 0x1FFF) | (addr & 0x2000)
			} else if gb.dmaCyclesModulo != 0 && !gb.halted && !gb.stopped {
				addr &= 0x2000
				addr |= (gb.dmaCurrentSrc - offset) & 0x1FFF
			} else {
				addr &= 0x2000 | ((gb.dmaCurrentSrc - offset) & 0x1FFF)
				gb.dmaPpuVramConflictAddr = addr
				gb.dmaPpuVramConflict = !gb.halted && !gb.stopped
			}
		} else {
			addr |= (gb.dmaCurrentSrc - offset) & 0x1FFF
		}
		bank := uint16(0)
		if gb.cgbVramBank {
			bank = 0x2000
		}
		gb.oam[uint8(uint16(gb.dmaCurrentDest)-offset)] = gb.vram[(addr&0x1FFF)|bank]
	}
	return gb.vram[addr]
}

const (
	fetcherGetTileT1 = iota
	fetcherGetTileT2
	fetcherGetTileDataLowerT1
	fetcherGetTileDataLowerT2
	fetcherGetTileDataHighT1
	fetcherGetTileDataHighT2
	fetcherPush
)

func (gb *GB) dataForTileSelGlitch(shouldUse, cgbDGlitch *bool) uint8 {
	*shouldUse = true
	*cgbDGlitch = false
	if gb.lastTileset {
		if gb.model != modelCGBD {
			*shouldUse = gb.currentTile&0x80 == 0
			return gb.currentTile
		}
		*cgbDGlitch = true
		*shouldUse = false
		gb.lastTileDataAddress &^= 0x1000
		return 0
	}
	return gb.dataForSelGlitch
}

// updateWxGlitch is GB_update_wx_glitch.
func (gb *GB) updateWxGlitch() {
	if !gb.isCGB {
		return
	}
	if gb.io[ioLCDC]&lcdcWinEnable == 0 || !gb.wyTriggered {
		gb.cgbWxGlitch = false
		return
	}
	if gb.io[ioWX] == 0 {
		gb.cgbWxGlitch = uint8(gb.positionInLine+16) <= 8 ||
			(gb.positionInLine == 0xF9 && gb.lineHasFractionalScrolling)
		return
	}
	gb.cgbWxGlitch = gb.positionInLine+7+b2u8(gb.windowIsBeingFetched) == gb.io[ioWX]
}

func (gb *GB) tileDataAddress(y uint8, highByte uint16) uint16 {
	var tileAddress uint16
	gb.lastTileset = gb.io[ioLCDC]&lcdcTileSel != 0
	if gb.lastTileset {
		tileAddress = uint16(gb.currentTile) * 0x10
	} else {
		tileAddress = uint16(int(int8(gb.currentTile))*0x10 + 0x1000)
	}
	if gb.currentTileAttributes&8 != 0 {
		tileAddress += 0x2000
	}
	yFlip := uint8(0)
	if gb.currentTileAttributes&0x40 != 0 {
		yFlip = 7
	}
	return tileAddress + uint16((y&7)^yFlip)*2 + highByte
}

func (gb *GB) advanceFetcherStateMachine(cycles *uint32) {
	switch gb.fetcherState {
	case fetcherGetTileT1:
		gb.updateWxGlitch()
		mapAddr := uint16(0x1800)
		if gb.io[ioLCDC]&lcdcWinEnable == 0 {
			gb.wxTriggered = false
		}
		if gb.io[ioLCDC]&lcdcBgMap != 0 && !gb.wxTriggered {
			mapAddr = 0x1C00
		} else if gb.io[ioLCDC]&lcdcWinMap != 0 && gb.wxTriggered {
			mapAddr = 0x1C00
		}
		y := gb.fetcherYValue()
		var x uint8
		if gb.wxTriggered {
			x = gb.windowTileX
		} else if uint8(gb.positionInLine+16) < 8 {
			x = gb.io[ioSCX] >> 3
		} else {
			sub := 0
			if gb.isCGB && !gb.duringObjectFetch {
				sub = 1
			}
			x = uint8(((int(gb.io[ioSCX]) + int(gb.positionInLine) + 8 - sub) / 8) & 0x1F)
		}
		if gb.model > modelCGBC {
			gb.fetcherY = y
		}
		gb.lastTileIndexAddress = mapAddr + uint16(x) + uint16(y/8)*32
		gb.fetcherState++

	case fetcherGetTileT2:
		if gb.cgbWxGlitch {
			gb.fetcherState++
			break
		}
		gb.dmaSync(cycles)
		gb.currentTile = gb.ppuVramRead(gb.lastTileIndexAddress)
		if gb.isCGB {
			gb.currentTileAttributes = gb.ppuVramRead(gb.lastTileIndexAddress + 0x2000)
		}
		gb.fetcherState++

	case fetcherGetTileDataLowerT1:
		gb.updateWxGlitch()
		var y uint8
		if gb.model > modelCGBC {
			y = gb.fetcherY
		} else {
			y = gb.fetcherYValue()
		}
		gb.lastTileDataAddress = gb.tileDataAddress(y, 0)
		gb.fetcherState++

	case fetcherGetTileDataLowerT2:
		if gb.cgbWxGlitch {
			gb.currentTileData[0] = gb.currentTileData[1]
			gb.fetcherState++
			break
		}
		gb.dmaSync(cycles)
		useGlitched := false
		cgbDGlitch := false
		if gb.tileSelGlitch {
			gb.currentTileData[0] = gb.dataForTileSelGlitch(&useGlitched, &cgbDGlitch)
		}
		if !useGlitched {
			gb.currentTileData[0] = gb.ppuVramRead(gb.lastTileDataAddress)
		}
		if gb.lastTileset && gb.tileSelGlitch {
			gb.dataForSelGlitch = gb.ppuVramRead(gb.lastTileDataAddress)
		} else if cgbDGlitch {
			gb.dataForSelGlitch = gb.ppuVramRead(gb.lastTileDataAddress &^ 0x1000)
		}
		gb.fetcherState++

	case fetcherGetTileDataHighT1:
		gb.updateWxGlitch()
		var y uint8
		if gb.model > modelCGBC {
			y = gb.fetcherY
		} else {
			y = gb.fetcherYValue()
		}
		gb.lastTileDataAddress = gb.tileDataAddress(y, 1)
		gb.fetcherState++

	case fetcherGetTileDataHighT2:
		if gb.cgbWxGlitch {
			gb.currentTileData[1] = gb.currentTileData[0]
			gb.fetcherState++
			if gb.wxTriggered {
				gb.windowTileX++
				gb.windowTileX &= 0x1F
			}
			break
		}
		gb.dmaSync(cycles)
		useGlitched := false
		cgbDGlitch := false
		if gb.tileSelGlitch {
			gb.currentTileData[1] = gb.dataForTileSelGlitch(&useGlitched, &cgbDGlitch)
			if cgbDGlitch {
				gb.lastTileDataAddress--
			}
		}
		if !useGlitched {
			gb.currentTileData[1] = gb.ppuVramRead(gb.lastTileDataAddress)
			gb.dataForSelGlitch = gb.currentTileData[1]
		}
		if gb.lastTileset && gb.tileSelGlitch {
			gb.dataForSelGlitch = gb.ppuVramRead(gb.lastTileDataAddress)
		} else if cgbDGlitch {
			gb.dataForSelGlitch = gb.ppuVramRead((uint16(b2u8(gb.tileSelGlitch)) &^ 0x1000) + 1)
		}
		if gb.wxTriggered {
			gb.windowTileX++
			gb.windowTileX &= 0x1F
		}
		gb.fetcherPush()

	default:
		gb.fetcherPush()
	}
}

func (gb *GB) fetcherPush() {
	gb.fetcherState = fetcherPush
	if gb.bgFifo.size > 0 {
		return
	}
	if gb.wyTriggered && gb.io[ioLCDC]&lcdcWinEnable == 0 && !gb.isCGB && !gb.disableWindowPixelInsertionGlitch {
		logicalPosition := gb.positionInLine + 7
		if logicalPosition > 167 {
			logicalPosition = 0
		}
		if gb.io[ioWX] == logicalPosition {
			gb.bgFifo.readEnd--
			gb.bgFifo.readEnd &= fifoLength - 1
			gb.bgFifo.fifo[gb.bgFifo.readEnd] = fifoItem{}
			gb.bgFifo.size = 1
			return
		}
	}
	gb.bgFifo.pushBgRow(gb.currentTileData[0], gb.currentTileData[1],
		gb.currentTileAttributes&7, gb.currentTileAttributes&0x80 != 0, gb.currentTileAttributes&0x20 != 0)
	gb.fetcherState = fetcherGetTileT1
}

func (gb *GB) getObjectLineAddress(y, tile, flags uint8) uint16 {
	height16 := gb.io[ioLCDC]&lcdcObjSize != 0
	mask := uint8(7)
	if height16 {
		mask = 0xF
	}
	tileY := (gb.currentLine - y) & mask
	if flags&0x40 != 0 {
		tileY ^= mask
	}
	t := tile
	if height16 {
		t = tile & 0xFE
	}
	lineAddress := uint16(t)*0x10 + uint16(tileY)*2
	if gb.cgbMode && flags&0x8 != 0 {
		lineAddress += 0x2000
	}
	return lineAddress
}

func flip(x uint8) uint8 {
	x = (x&0xF0)>>4 | (x&0x0F)<<4
	x = (x&0xCC)>>2 | (x&0x33)<<2
	x = (x&0xAA)>>1 | (x&0x55)<<1
	return x
}

func (gb *GB) getTileData(tileX, y uint8, mapAddr uint16) (attributes, data0, data1 uint8) {
	idx := mapAddr + uint16(tileX&0x1F) + uint16(y/8)*32
	currentTile := gb.vram[idx]
	if gb.isCGB {
		attributes = gb.vram[0x2000+idx]
	}
	var tileAddress uint16
	if gb.io[ioLCDC]&lcdcTileSel != 0 {
		tileAddress = uint16(currentTile) * 0x10
	} else {
		tileAddress = uint16(int(int8(currentTile))*0x10 + 0x1000)
	}
	if attributes&8 != 0 {
		tileAddress += 0x2000
	}
	yFlip := uint8(0)
	if attributes&0x40 != 0 {
		yFlip = 7
	}
	data0 = gb.vram[tileAddress+uint16((y&7)^yFlip)*2]
	data1 = gb.vram[tileAddress+uint16((y&7)^yFlip)*2+1]
	if attributes&0x20 != 0 {
		data0 = flip(data0)
		data1 = flip(data1)
	}
	return
}

// objectPixel mirrors the bitfield struct in render_line.
type objectPixel struct {
	pixel      uint8 // :2
	priority   uint8 // :6
	palette    uint8 // :3
	bgPriority bool
}

func (gb *GB) renderLine() {
	if gb.screen == nil {
		return
	}
	if gb.currentLine > 144 {
		return
	}
	var objectBuffer [160 + 16]objectPixel

	if gb.nVisibleObjs != 0 && gb.io[ioLCDC]&lcdcObjEn != 0 {
		for gb.nVisibleObjs != 0 {
			objectIndex := gb.visibleObjs[gb.nVisibleObjs-1]
			priority := uint8(0)
			if gb.objectPriority != objectPriorityX {
				priority = objectIndex
			}
			oy := gb.oam[objectIndex*4]
			ox := gb.oam[objectIndex*4+1]
			otile := gb.oam[objectIndex*4+2]
			oflags := gb.oam[objectIndex*4+3]
			gb.nVisibleObjs--

			lineAddress := gb.getObjectLineAddress(oy, otile, oflags)
			data0 := gb.vram[lineAddress]
			data1 := gb.vram[lineAddress+1]
			if gb.nVisibleObjs == 0 {
				gb.dataForSelGlitch = data1
			}
			if oflags&0x20 != 0 {
				data0 = flip(data0)
				data1 = flip(data1)
			}
			if ox >= 168 {
				continue
			}
			for x := 0; x < 8; x++ {
				p := &objectBuffer[int(ox)+x]
				pixel := (data0 >> 7) | ((data1 >> 7) << 1)
				data0 <<= 1
				data1 <<= 1
				if pixel != 0 && (p.pixel == 0 || priority < p.priority) {
					p.pixel = pixel
					p.priority = priority & 0x3F
					if gb.cgbMode {
						p.palette = oflags & 7
					} else {
						p.palette = (oflags & 0x10) >> 4
					}
					p.bgPriority = oflags&0x80 != 0
				}
			}
		}
	}

	screen := gb.screen[width*int(gb.currentLine) : width*int(gb.currentLine)+width]
	obp := 8

	if !gb.cgbMode && gb.io[ioLCDC]&lcdcBgEn == 0 {
		bgIndex := uint8(0)
		if !gb.cgbMode {
			bgIndex = gb.io[ioBGP] & 3
		}
		bg := gb.bgPalRGB[bgIndex]
		for i := 0; i < 160; i++ {
			ob := &objectBuffer[obp]
			if ob.pixel != 0 {
				pixel := ob.pixel
				if !gb.cgbMode {
					pixel = (gb.io[ioOBP0+int(ob.palette)] >> (pixel << 1)) & 3
				}
				screen[i] = gb.objPalRGB[pixel+(ob.palette&7)*4]
			} else {
				screen[i] = bg
			}
			obp++
		}
		return
	}

	pixels := 0
	tileX := gb.io[ioSCX] / 8
	fractionalScroll := int(gb.io[ioSCX] & 7)
	mapAddr := uint16(0x1800)
	if gb.io[ioLCDC]&lcdcBgMap != 0 {
		mapAddr = 0x1C00
	}
	y := gb.currentLine + gb.io[ioSCY]
	attributes, data0, data1 := gb.getTileData(tileX, y, mapAddr)

	doPixel := func() {
		pixel := (data0 >> 7) | ((data1 >> 7) << 1)
		data0 <<= 1
		data1 <<= 1
		ob := &objectBuffer[obp]
		if ob.pixel != 0 && (pixel == 0 || !(ob.bgPriority || attributes&0x80 != 0) || gb.io[ioLCDC]&lcdcBgEn == 0) {
			pixel = ob.pixel
			if !gb.cgbMode {
				pixel = (gb.io[ioOBP0+int(ob.palette)] >> (pixel << 1)) & 3
			}
			screen[pixels] = gb.objPalRGB[pixel+(ob.palette&7)*4]
		} else {
			if !gb.cgbMode {
				pixel = (gb.io[ioBGP] >> (pixel << 1)) & 3
			}
			screen[pixels] = gb.bgPalRGB[pixel+(attributes&7)*4]
		}
		pixels++
		obp++
	}

	data0 <<= fractionalScroll
	data1 <<= fractionalScroll
	checkWindow := gb.wyTriggered && gb.io[ioLCDC]&lcdcWinEnable != 0
	activate := false
	for i := fractionalScroll; i < 8; i++ {
		if checkWindow && int(gb.io[ioWX]) == pixels+7 {
			activate = true
			break
		}
		doPixel()
	}
	for {
		if activate {
			activate = false
			checkWindow = false
			if gb.io[ioLCDC]&lcdcWinMap != 0 {
				mapAddr = 0x1C00
			} else {
				mapAddr = 0x1800
			}
			tileX = 0xFF
			gb.windowY++
			y = gb.windowY
		}
		tileX++

		for pixels < 160-8 {
			attributes, data0, data1 = gb.getTileData(tileX, y, mapAddr)
			for i := 0; i < 8; i++ {
				if checkWindow && int(gb.io[ioWX]) == pixels+7 {
					activate = true
					break
				}
				doPixel()
			}
			if activate {
				break
			}
			tileX++
		}
		if activate {
			continue
		}

		gb.fetcherState = uint8((160 - pixels) & 7)
		attributes, data0, data1 = gb.getTileData(tileX, y, mapAddr)
		for pixels < 160 {
			if checkWindow && int(gb.io[ioWX]) == pixels+7 {
				activate = true
				break
			}
			doPixel()
		}
		if activate {
			continue
		}
		tileX++
		break
	}
	_, gb.currentTileData[0], gb.currentTileData[1] = gb.getTileData(tileX, y, mapAddr)
}

func (gb *GB) mode3BatchingLengthCalc() uint16 {
	if gb.positionInLine != 0xF0 {
		return 0
	}
	if gb.model&modelNoSFCBit != 0 {
		return 0
	}
	if gb.hdmaOn {
		return 0
	}
	if gb.stopped {
		return 0
	}
	if gb.isDmaActive() {
		return 0
	}
	if gb.wxTriggered {
		return 0
	}
	if gb.wyTriggered {
		if gb.io[ioLCDC]&lcdcWinEnable != 0 {
			if gb.io[ioWX] < 7 || gb.io[ioWX] == 166 || gb.io[ioWX] == 167 {
				return 0
			}
		} else {
			if gb.io[ioWX] < 167 && !gb.isCGB {
				return 0
			}
		}
	}
	if gb.nVisibleObjs == 0 && !(gb.wyTriggered && gb.io[ioLCDC]&lcdcWinEnable != 0) {
		return 167 + uint16(gb.io[ioSCX]&7)
	}
	if gb.hdmaOnHblank {
		return 0
	}
	if gb.io[ioSTAT]&0x8 == 0 {
		return 300
	}
	if gb.interruptEnable&2 == 0 {
		return 300
	}
	return 0
}

func (gb *GB) xForObjectMatch() uint8 {
	ret := gb.positionInLine + 8
	if ret > 0xF0 {
		return 0
	}
	return ret
}

func (gb *GB) updateFrameParity() {
	if gb.model <= ModelCGBE {
		gb.isOddFrame = !gb.isOddFrame
	} else {
		for gb.frameParityTicks > lcdcPeriod*2 {
			gb.frameParityTicks -= lcdcPeriod * 2
			gb.isOddFrame = !gb.isOddFrame
		}
	}
}

// displaySync is GB_display_sync.
func (gb *GB) displaySync() { gb.displayRun(0, true) }

// dsleep is GB_SLEEP for the display unit (divisor 2). It returns true when
// the state machine must suspend.
func (gb *GB) dsleep(state int32, cycles int32) bool {
	gb.displayCycles -= cycles * 2
	if gb.displayCycles <= 0 {
		gb.displayState = state
		return true
	}
	return false
}

// Virtual states (loop heads and goto targets) that are never stored in
// display_state; SameBoy's own resume points keep their GB_STATE numbers.
const (
	dsLcdOffLoop  = 100
	dsLineLoop    = 101
	dsOamLoopInit = 102
	dsOamLoop     = 103
	dsOamDone     = 104
	dsMode3Start  = 110
	dsMode3Loop   = 111
	dsMode3Obj    = 112
	dsObjLoop     = 113
	dsObjFetch    = 114
	dsObjFetch2   = 115
	dsAbortObj    = 116
	dsVblankLoop  = 120
	dsLine153     = 140
	dsSkipSlow    = 130
)

// displayRun is GB_display_run.
func (gb *GB) displayRun(cycles uint32, force bool) {
	if gb.wyTriggered {
		gb.wyCheckScheduled = false
	} else if gb.wyCheckScheduled {
		force = true
		var cyclesToCheck uint32
		if gb.cgbDoubleSpeed {
			cyclesToCheck = 8 - ((uint32(gb.wyCheckModulo) + 6) & 7)
		} else if gb.isCGB {
			cyclesToCheck = 8 - ((uint32(gb.wyCheckModulo) + 0) & 7)
		} else {
			cyclesToCheck = 8 - ((uint32(gb.wyCheckModulo) + 2) & 7)
		}
		if cycles >= cyclesToCheck {
			gb.wyCheckScheduled = false
			gb.displayRun(cyclesToCheck, true)
			gb.wyCheck()
			if gb.displayState == 21 && gb.isCGB && !gb.cgbDoubleSpeed {
				gb.wyJustChecked = true
			}
			cycles -= cyclesToCheck
		}
	}

	if gb.io[ioLCDC]&lcdcEnable != 0 && int32(uint32(gb.cyclesForLine)*2+cycles+uint32(gb.displayCycles)) > lineLength*2 {
		firstBatch := uint32(lineLength*2) - uint32(gb.cyclesForLine)*2 + uint32(gb.displayCycles)
		gb.displayRun(firstBatch, force)
		cycles -= firstBatch
		if gb.displayState == 22 {
			gb.io[ioSTAT] &^= 3
			gb.modeForInterrupt = 0
			gb.statUpdate()
		}
		gb.displayState = 9
		gb.displayCycles = 0
	}
	if gb.delayedGlitchHblankInterrupt && cycles != 0 && gb.currentLine < lines {
		gb.delayedGlitchHblankInterrupt = false
		gb.modeForInterrupt = 0
		gb.statUpdate()
		gb.modeForInterrupt = 3
	}
	gb.cyclesSinceVblankCallback += cycles / 2
	gb.frameParityTicks += cycles
	gb.wyCheckModulo += uint8(cycles)

	if cycles < gb.frameRepeatCountdown {
		gb.frameRepeatCountdown -= cycles
	} else {
		gb.frameRepeatCountdown = 0
	}

	if gb.stopped && !gb.isCGB {
		if gb.cyclesSinceVblankCallback >= lcdcPeriod {
			gb.displayVblank(VblankArtificial)
		}
		return
	}

	allowBatching := !force
	gb.displayCycles += int32(cycles)
	if gb.displayCycles <= 0 {
		return
	}

	st := gb.displayState
	for {
		switch st {
		default:
			gb.wyCheckModulo = uint8(cycles)
			gb.wyJustChecked = false
			if gb.io[ioLCDC]&lcdcEnable == 0 {
				st = dsLcdOffLoop
				continue
			}
			if !gb.isCGB {
				if gb.dsleep(23, 1) {
					return
				}
			}
			fallthrough
		case 23:
			gb.currentLine = 0
			gb.windowY = 0xFF
			gb.wyTriggered = false
			gb.positionInLine = 0xF0
			gb.lineHasFractionalScrolling = false
			gb.lyForComparison = 0
			gb.io[ioSTAT] &^= 3
			gb.modeForInterrupt = 0xFF
			gb.oamReadBlocked = false
			gb.vramReadBlocked = false
			gb.oamWriteBlocked = false
			gb.vramWriteBlocked = false
			gb.cgbPalettesBlocked = false
			gb.cyclesForLine = mode2Length - 4
			gb.statUpdate()
			if gb.dsleep(2, mode2Length-4) {
				return
			}
			fallthrough
		case 2:
			gb.oamWriteBlocked = true
			gb.cyclesForLine += 2
			gb.statUpdate()
			if gb.dsleep(34, 2) {
				return
			}
			fallthrough
		case 34:
			gb.nVisibleObjs = 0
			gb.origNVisibleObjs = 0
			gb.cyclesForLine += 8
			gb.io[ioSTAT] &^= 3
			gb.io[ioSTAT] |= 3
			gb.modeForInterrupt = 3
			gb.oamWriteBlocked = true
			gb.oamReadBlocked = true
			gb.vramReadBlocked = gb.cgbDoubleSpeed
			gb.vramWriteBlocked = gb.cgbDoubleSpeed
			if !gb.isCGB {
				gb.vramReadBlocked = true
				gb.vramWriteBlocked = true
			}
			gb.cyclesForLine += 2
			if gb.dsleep(37, 2) {
				return
			}
			fallthrough
		case 37:
			gb.cgbPalettesBlocked = true
			gb.cyclesForLine += 3
			if gb.dsleep(38, 3) {
				return
			}
			fallthrough
		case 38:
			gb.vramReadBlocked = true
			gb.vramWriteBlocked = true
			gb.wxTriggered = false
			st = dsMode3Start
			continue

		case dsLcdOffLoop:
			if gb.cyclesSinceVblankCallback < lcdcPeriod {
				if gb.dsleep(1, int32(lcdcPeriod-gb.cyclesSinceVblankCallback)) {
					return
				}
			}
			fallthrough
		case 1:
			gb.updateFrameParity()
			gb.displayVblank(VblankLCDOff)
			st = dsLcdOffLoop
			continue

		case 9:
			if gb.currentLine < lines {
				dest := int(gb.lcdX) + int(gb.currentLine)*width
				var color uint32
				if gb.isCGB {
					color = gb.convertRGB15(0x7FFF)
				} else {
					color = gb.bgPalRGB[4]
				}
				for gb.lcdX < 160 {
					gb.screen[dest] = color
					dest++
					gb.lcdX++
				}
			}
			gb.nVisibleObjs = gb.origNVisibleObjs
			gb.currentLine++
			gb.wyCheck()
			gb.cyclesForLine = 0
			if gb.currentLine != lines {
				gb.cyclesForLine = 2
				if gb.dsleep(28, 2) {
					return
				}
				st = 28
				continue
			}
			if gb.positionInLine >= 156 && gb.positionInLine < 0xF0 {
				gb.delayedGlitchHblankInterrupt = true
			}
			gb.positionInLine = 0xF0
			gb.lineHasFractionalScrolling = false
			st = dsLineLoop
			continue
		case 28:
			gb.io[ioLY] = gb.currentLine
			if gb.positionInLine >= 156 && gb.positionInLine < 0xF0 {
				gb.delayedGlitchHblankInterrupt = true
			}
			gb.statUpdate()
			gb.positionInLine = 0xF1 // -15
			st = dsMode3Start
			continue

		// Lines 0 - 143
		case dsLineLoop:
			if gb.currentLine >= lines {
				st = dsVblankLoop
				continue
			}
			gb.wyCheck()
			gb.oamWriteBlocked = gb.isCGB && !gb.cgbDoubleSpeed
			gb.accessedOamRow = 0
			if gb.dsleep(35, 2) {
				return
			}
			fallthrough
		case 35:
			gb.oamWriteBlocked = gb.isCGB
			if gb.dsleep(6, 1) {
				return
			}
			fallthrough
		case 6:
			gb.io[ioLY] = gb.currentLine
			gb.oamReadBlocked = !gb.cgbDoubleSpeed || gb.model >= modelCGBD
			if gb.currentLine != 0 {
				gb.lyForComparison = 0xFFFF
			} else {
				gb.lyForComparison = 0
			}
			if gb.currentLine != 0 {
				gb.modeForInterrupt = 2
				gb.io[ioSTAT] &^= 3
			} else if !gb.isCGB {
				gb.io[ioSTAT] &^= 3
			}
			gb.statUpdate()
			if gb.dsleep(7, 1) {
				return
			}
			fallthrough
		case 7:
			gb.oamReadBlocked = true
			gb.io[ioSTAT] &^= 3
			gb.io[ioSTAT] |= 2
			gb.modeForInterrupt = 2
			gb.oamWriteBlocked = true
			gb.lyForComparison = uint16(gb.currentLine)
			gb.wyCheck()
			gb.statUpdate()
			gb.modeForInterrupt = 0xFF
			gb.statUpdate()
			gb.nVisibleObjs = 0
			gb.origNVisibleObjs = 0
			if !gb.isDmaActive() && !gb.oamPpuBlocked {
				st = 5
				continue
			}
			st = dsOamLoopInit
			continue
		case 5:
			if allowBatching && gb.displayCycles < 80*2 {
				gb.displayState = 5
				return
			}
			fallthrough
		case dsOamLoopInit:
			gb.oamSearchIndex = 0
			fallthrough
		case dsOamLoop:
			if gb.oamSearchIndex >= 40 {
				st = dsOamDone
				continue
			}
			if gb.isCGB {
				gb.addObjectFromIndex(gb.oamSearchIndex)
			}
			if gb.dsleep(8, 2) {
				return
			}
			fallthrough
		case 8:
			if !gb.isCGB {
				gb.addObjectFromIndex(gb.oamSearchIndex)
				gb.accessedOamRow = (gb.oamSearchIndex&^1)*4 + 8
			}
			if gb.oamSearchIndex == 37 {
				gb.vramReadBlocked = !gb.isCGB
				gb.vramWriteBlocked = false
				gb.cgbPalettesBlocked = false
				gb.oamWriteBlocked = gb.isCGB
			}
			gb.oamSearchIndex++
			st = dsOamLoop
			continue
		case dsOamDone:
			gb.cyclesForLine = mode2Length + 4
			gb.origNVisibleObjs = gb.nVisibleObjs
			gb.accessedOamRow = 0xFF
			gb.io[ioSTAT] &^= 3
			gb.io[ioSTAT] |= 3
			gb.modeForInterrupt = 3
			gb.vramReadBlocked = true
			gb.vramWriteBlocked = true
			gb.cgbPalettesBlocked = false
			gb.oamWriteBlocked = true
			gb.oamReadBlocked = true
			gb.statUpdate()
			gb.cyclesForLine += 3
			if gb.dsleep(10, 3) {
				return
			}
			fallthrough
		case 10:
			gb.cgbPalettesBlocked = true
			gb.cyclesForLine += 2
			if gb.dsleep(32, 2) {
				return
			}
			fallthrough
		case 32, dsMode3Start:
			gb.disableWindowPixelInsertionGlitch = false
			gb.bgFifo.clear()
			gb.oamFifo.clear()
			gb.bgFifo.pushBgRow(0, 0, 0, false, false)
			gb.lcdX = 0
			gb.fetcherState = fetcherGetTileT1
			gb.mode3BatchingLength = gb.mode3BatchingLengthCalc()
			if gb.mode3BatchingLength != 0 {
				st = 3
				continue
			}
			st = dsMode3Loop
			continue
		case 3:
			if allowBatching && gb.displayCycles < int32(gb.mode3BatchingLength)*2 {
				gb.displayState = 3
				return
			}
			if gb.displayCycles/2 >= int32(gb.mode3BatchingLength) {
				gb.positionInLine = 160
				gb.lcdX = 160
				gb.cyclesForLine += gb.mode3BatchingLength
				gb.renderLine()
				if gb.dsleep(4, int32(gb.mode3BatchingLength)) {
					return
				}
				st = dsSkipSlow
				continue
			}
			st = dsMode3Loop
			continue
		case 4:
			st = dsSkipSlow
			continue

		case dsMode3Loop:
			gb.wx166InterruptGlitch = false
			if gb.wyJustChecked {
				gb.wyJustChecked = false
			} else if !gb.wxTriggered && gb.wyTriggered && gb.io[ioLCDC]&lcdcWinEnable != 0 {
				shouldActivateWindow := false
				wx := gb.io[ioWX]
				if wx == 0 {
					if gb.positionInLine == 0xF9 {
						shouldActivateWindow = true
					} else if gb.positionInLine == 0xF0 && gb.io[ioSCX]&7 != 0 {
						shouldActivateWindow = true
					} else if gb.positionInLine >= 0xF1 && gb.positionInLine <= 0xF8 {
						shouldActivateWindow = true
					}
				} else if int(wx) < 166+int(b2u8(gb.isCGB)) {
					if wx == gb.positionInLine+7 {
						shouldActivateWindow = true
					} else if !gb.isCGB && wx == gb.positionInLine+6 && !gb.wxJustChanged {
						shouldActivateWindow = true
						if gb.model&modelFamilyMask == modelDMGFamily {
							if gb.lcdX > 0 {
								gb.lcdX--
							}
						}
					}
				}
				if shouldActivateWindow {
					gb.windowY++
					gb.windowTileX = 0
					gb.bgFifo.clear()
					if gb.io[ioWX] == 0 && gb.io[ioSCX]&7 != 0 && !gb.isCGB {
						gb.cyclesForLine++
						if gb.dsleep(42, 1) {
							return
						}
					} else if gb.io[ioWX] == 166 {
						gb.wx166InterruptGlitch = true
					}
					st = 42
					continue
				} else if !gb.isCGB && gb.io[ioWX] == 166 && gb.io[ioWX] == gb.positionInLine+7 {
					gb.windowY++
				}
			}
			st = dsMode3Obj
			continue
		case 42:
			gb.wxTriggered = true
			gb.fetcherState = fetcherGetTileT1
			gb.windowIsBeingFetched = true
			fallthrough
		case dsMode3Obj:
			if gb.io[ioWX] == gb.positionInLine+7 &&
				(!gb.isCGB || gb.io[ioWX] == 0) &&
				gb.wxTriggered && !gb.windowIsBeingFetched &&
				gb.fetcherState == fetcherGetTileT1 &&
				gb.bgFifo.size == 8 {
				gb.insertBgPixel = true
			}
			for gb.nVisibleObjs != 0 && gb.objectsX[gb.nVisibleObjs-1] < gb.xForObjectMatch() {
				gb.nVisibleObjs--
			}
			gb.duringObjectFetch = true
			fallthrough
		case dsObjLoop:
			if !(gb.nVisibleObjs != 0 &&
				(gb.io[ioLCDC]&lcdcObjEn != 0 || gb.isCGB) &&
				gb.objectsX[gb.nVisibleObjs-1] == gb.xForObjectMatch()) {
				st = dsAbortObj
				continue
			}
			fallthrough
		case dsObjFetch:
			if gb.fetcherState < fetcherGetTileDataHighT2 || gb.bgFifo.size == 0 {
				gb.advanceFetcherStateMachine(&cycles)
				gb.cyclesForLine++
				if gb.dsleep(27, 1) {
					return
				}
				st = 27
				continue
			}
			st = dsObjFetch2
			continue
		case 27:
			if gb.objectFetchAborted {
				st = dsAbortObj
				continue
			}
			st = dsObjFetch
			continue
		case dsObjFetch2:
			gb.advanceFetcherStateMachine(&cycles)
			gb.cyclesForLine++
			if gb.dsleep(41, 1) {
				return
			}
			fallthrough
		case 41:
			if gb.objectFetchAborted {
				st = dsAbortObj
				continue
			}
			gb.advanceFetcherStateMachine(&cycles)
			gb.dmaSync(&cycles)
			gb.mode2YBus = gb.ppuOamRead(gb.visibleObjs[gb.nVisibleObjs-1]*4 + 2)
			gb.mode2XBus = gb.ppuOamRead(gb.visibleObjs[gb.nVisibleObjs-1]*4 + 3) // object_flags
			gb.cyclesForLine += 2
			if gb.dsleep(20, 2) {
				return
			}
			fallthrough
		case 20:
			if gb.objectFetchAborted {
				st = dsAbortObj
				continue
			}
			gb.dmaSync(&cycles)
			gb.objectLowLineAddress = gb.getObjectLineAddress(gb.objectsY[gb.nVisibleObjs-1], gb.mode2YBus, gb.mode2XBus)
			gb.objectTileData[0] = gb.ppuVramRead(gb.objectLowLineAddress)
			gb.cyclesForLine += 2
			if gb.dsleep(39, 2) {
				return
			}
			fallthrough
		case 39:
			if gb.objectFetchAborted {
				st = dsAbortObj
				continue
			}
			gb.duringObjectFetch = false
			gb.cyclesForLine++
			gb.objectLowLineAddress = gb.getObjectLineAddress(gb.objectsY[gb.nVisibleObjs-1], gb.mode2YBus, gb.mode2XBus)
			gb.dmaSync(&cycles)
			gb.objectTileData[1] = gb.ppuVramRead(gb.objectLowLineAddress + 1)
			if gb.dsleep(40, 1) {
				return
			}
			fallthrough
		case 40:
			{
				flags := gb.mode2XBus
				palette := uint8(0)
				if flags&0x10 != 0 {
					palette = 1
				}
				if gb.cgbMode {
					palette = flags & 7
				}
				prio := uint8(0)
				if gb.objectPriority == objectPriorityIndex {
					prio = gb.visibleObjs[gb.nVisibleObjs-1]
				}
				gb.oamFifo.overlayObjectRow(gb.objectTileData[0], gb.objectTileData[1], palette,
					flags&0x80 != 0, prio, flags&0x20 != 0)
				if gb.vramPpuBlocked {
					gb.dataForSelGlitch = 0xFF
				} else {
					gb.dataForSelGlitch = gb.vram[gb.objectLowLineAddress+1]
				}
				gb.nVisibleObjs--
			}
			st = dsObjLoop
			continue

		case dsAbortObj:
			gb.objectFetchAborted = false
			gb.duringObjectFetch = false
			gb.renderPixelIfPossible()
			gb.advanceFetcherStateMachine(&cycles)
			if gb.positionInLine == 160 {
				st = dsSkipSlow
				continue
			}
			gb.cyclesForLine++
			if gb.dsleep(21, 1) {
				return
			}
			fallthrough
		case 21:
			if gb.wx166InterruptGlitch {
				gb.modeForInterrupt = 0
				gb.statUpdate()
			}
			st = dsMode3Loop
			continue

		case dsSkipSlow:
			gb.positionInLine = 0xF0
			gb.lineHasFractionalScrolling = false
			if gb.fetcherState == fetcherGetTileDataHighT1 || gb.fetcherState == fetcherGetTileDataHighT2 {
				gb.currentTileData[1] = gb.currentTileData[0]
			}
			for gb.lcdX != 160 && gb.screen != nil {
				dest := int(gb.lcdX) + int(gb.currentLine)*width
				if gb.lcdX == 0 {
					gb.screen[dest] = gb.bgPalRGB[0]
				} else {
					gb.screen[dest] = gb.screen[dest-1]
				}
				gb.lcdX++
			}
			if gb.currentLine == 143 {
				gb.windowY = 0xFF
			}
			if !gb.isCGB && gb.wyTriggered && gb.io[ioLCDC]&lcdcWinEnable != 0 && gb.io[ioWX] == 166 {
				gb.wxTriggered = true
				gb.windowTileX = 1
				gb.windowY++
			} else {
				gb.wxTriggered = false
			}
			if !gb.cgbDoubleSpeed {
				gb.io[ioSTAT] &^= 3
				gb.modeForInterrupt = 0
				gb.oamReadBlocked = gb.model >= modelCGBD
				gb.vramReadBlocked = false
				gb.oamWriteBlocked = false
				gb.vramWriteBlocked = false
			}
			gb.cyclesForLine++
			if gb.dsleep(22, 1) {
				return
			}
			fallthrough
		case 22:
			gb.io[ioSTAT] &^= 3
			gb.modeForInterrupt = 0
			gb.oamReadBlocked = false
			gb.vramReadBlocked = false
			gb.oamWriteBlocked = false
			gb.vramWriteBlocked = false
			gb.statUpdate()
			gb.cyclesForLine += 2
			if gb.dsleep(33, 2) {
				return
			}
			fallthrough
		case 33:
			gb.cgbPalettesBlocked = !gb.cgbDoubleSpeed
			if gb.hdmaOnHblank && !gb.halted && !gb.stopped {
				gb.hdmaOn = true
			}
			gb.cyclesForLine += 2
			if gb.dsleep(36, 2) {
				return
			}
			fallthrough
		case 36:
			gb.cgbPalettesBlocked = false
			if gb.cyclesForLine > lineLength-2 {
				gb.cyclesForLine = 0
				if gb.dsleep(43, lineLength-int32(gb.cyclesForLine)) {
					return
				}
				st = 9
				continue
			}
			{
				cfl := gb.cyclesForLine
				gb.cyclesForLine = 0
				if gb.dsleep(11, lineLength-int32(cfl)-2) {
					return
				}
			}
			fallthrough
		case 11:
			gb.cyclesForLine = 0
			if gb.dsleep(31, 2) {
				return
			}
			fallthrough
		case 31:
			if gb.currentLine != lines-1 {
				gb.modeForInterrupt = 2
			}
			gb.currentLcdLine++
			gb.currentLine++
			st = dsLineLoop
			continue
		case 43:
			st = 9
			continue

		// Lines 144 - 152
		case dsVblankLoop:
			if gb.currentLine >= virtualLines-1 {
				st = dsLine153
				continue
			}
			gb.lyForComparison = 0xFFFF
			gb.statUpdate()
			if gb.dsleep(26, 2) {
				return
			}
			fallthrough
		case 26:
			gb.io[ioLY] = gb.currentLine
			if gb.currentLine == lines && !gb.statInterruptLine && gb.io[ioSTAT]&0x20 != 0 {
				gb.io[ioIF] |= 2
			}
			if gb.dsleep(12, 2) {
				return
			}
			fallthrough
		case 12:
			if gb.delayedGlitchHblankInterrupt {
				gb.delayedGlitchHblankInterrupt = false
				gb.modeForInterrupt = 0
			}
			gb.lyForComparison = uint16(gb.currentLine)
			gb.statUpdate()
			if gb.dsleep(24, 1) {
				return
			}
			fallthrough
		case 24:
			if gb.currentLine == lines {
				gb.io[ioSTAT] &^= 3
				gb.io[ioSTAT] |= 1
				gb.io[ioIF] |= 1
				if !gb.statInterruptLine && gb.io[ioSTAT]&0x20 != 0 {
					gb.io[ioIF] |= 2
				}
				gb.modeForInterrupt = 1
				gb.statUpdate()
				if gb.frameSkipState == frameskipLCDTurnedOn {
					if gb.isCGB {
						gb.displayVblank(VblankNormal)
						gb.frameSkipState = frameskipFirstFrameRender
					} else {
						gb.updateFrameParity()
						gb.displayVblank(VblankNormal)
						gb.frameSkipState = frameskipFirstFrameRender
					}
				} else {
					gb.updateFrameParity()
					gb.displayVblank(VblankNormal)
				}
			}
			if gb.model > ModelCGBE {
				gb.frameRepeatCountdown = lines*lineLength*2 + 5982
			} else {
				gb.frameRepeatCountdown = lines*lineLength*2 + 3640
			}
			if uint32(gb.displayCycles) < gb.frameRepeatCountdown {
				gb.frameRepeatCountdown -= uint32(gb.displayCycles)
			} else {
				gb.frameRepeatCountdown = 0
			}
			if gb.dsleep(13, lineLength-5) {
				return
			}
			fallthrough
		case 13:
			gb.currentLine++
			st = dsVblankLoop
			continue

		// Line 153
		case dsLine153:
			gb.lyForComparison = 0xFFFF
			gb.statUpdate()
			if gb.dsleep(19, 2) {
				return
			}
			fallthrough
		case 19:
			gb.io[ioLY] = 153
			{
				n := int32(4)
				if gb.model > modelCGBC {
					n = 2
				}
				if gb.dsleep(14, n) {
					return
				}
			}
			fallthrough
		case 14:
			if gb.model <= modelCGBC && !gb.cgbDoubleSpeed {
				gb.io[ioLY] = 0
			}
			gb.lyForComparison = 153
			gb.statUpdate()
			{
				n := int32(2)
				if gb.model > modelCGBC {
					n = 4
				}
				if gb.dsleep(15, n) {
					return
				}
			}
			fallthrough
		case 15:
			gb.io[ioLY] = 0
			if gb.model > modelCGBC || gb.cgbDoubleSpeed {
				gb.lyForComparison = 153
			} else {
				gb.lyForComparison = 0xFFFF
			}
			gb.statUpdate()
			if gb.dsleep(16, 4) {
				return
			}
			fallthrough
		case 16:
			gb.lyForComparison = 0
			gb.statUpdate()
			if gb.dsleep(29, 12) {
				return
			}
			fallthrough
		case 29:
			if gb.dsleep(17, lineLength-24) {
				return
			}
			fallthrough
		case 17:
			gb.currentLine = 0
			gb.wyTriggered = false
			gb.currentLcdLine = 0
			st = dsLineLoop
			continue
		}
	}
}
