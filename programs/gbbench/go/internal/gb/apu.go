package gb

import "math"

const (
	bandLimitedWidth   = 64
	bandLimitedPhases  = 256
	bandLimitedOne     = 0x10000
	quickMultiplyCount = 64

	dacDecaySpeed  = 20000
	dacAttackSpeed = 20000

	maxChAmp = 0xFF0
	chStep   = maxChAmp / 0xF / 8
)

const (
	chSquare1 = iota
	chSquare2
	chWave
	chNoise
	nChannels
)

const (
	skipDivEventInactive = iota
	skipDivEventSkipped
	skipDivEventSkip
)

const (
	highpassOff = iota
	highpassAccurate
	highpassRemoveDCOffset
)

type envelopeClock struct {
	locked     bool
	clock      bool
	shouldLock bool
}

type squareChannel struct {
	pulseLength        uint16
	currentVolume      uint8
	volumeCountdown    uint8
	currentSampleIndex uint8
	sampleSurpressed   bool
	sampleCountdown    uint16
	sampleLength       uint16
	lengthEnabled      bool
	envelopeClock      envelopeClock
	delay              uint8
	didTick            bool
	justReloaded       bool
}

type waveChannel struct {
	enable              bool
	pulseLength         uint16
	shift               uint8
	sampleLength        uint16
	lengthEnabled       bool
	sampleCountdown     uint16
	currentSampleIndex  uint8
	currentSampleByte   uint8
	waveFormJustRead    bool
	pulsed              bool
	buggedReadCountdown uint8
}

type noiseChannel struct {
	pulseLength       uint16
	currentVolume     uint8
	volumeCountdown   uint8
	lfsr              uint16
	narrow            bool
	counterCountdown  uint8
	counter           uint16
	lengthEnabled     bool
	alignment         uint8
	currentLfsrSample bool
	didStepCounter    bool
	countdownReloaded bool
	dmgDelayedStart   uint8
	envelopeClock     envelopeClock
}

// apuState is GB_apu_t.
type apuState struct {
	globalEnable bool
	apuCycles    uint16

	samples  [nChannels]uint8
	isActive [nChannels]bool

	divDivider uint8
	lfDiv      uint8

	squareSweepCountdown                     uint8
	squareSweepCalculateCountdown            uint8
	squareSweepCalculateCountdownReloadTimer uint8
	sweepLengthAddend                        uint16
	shadowSweepSampleLength                  uint16
	unshiftedSweep                           bool
	squareSweepInstantCalculationDone        bool

	channel1RestartHold     uint8
	channel1CompletedAddend uint16
	squareChannels          [2]squareChannel
	waveChannel             waveChannel
	noiseChannel            noiseChannel

	skipDivEvent uint8
	pcmMask      [2]uint8

	apuCyclesIn2MHz     bool
	pendingEnvelopeTick bool

	noiseCounterActive           bool
	noiseBackgroundCounterActive bool
	lfsrSteppedInNarrow          bool
	lfsrBit7BeforeStep           bool
	noiseStartedWithDacDisabled  bool
	noiseFeedbackLatch           bool
	squareClockActive            [2]bool
	squareDutyOutput             [2]bool
}

type stereo32 struct{ left, right int32 }

// bandLimited is GB_band_limited_t.
type bandLimited struct {
	buffer           [bandLimitedWidth * 2]stereo32
	output           stereo32
	pos              uint8
	input            Sample
	lastOutput       Sample
	silenceDetection uint32
}

type dacDelayEntry struct {
	multiplier [nChannels]uint8
	enabled    uint8
}

// apuOutput is GB_apu_output_t.
type apuOutput struct {
	sampleRate                 uint32
	sampleCycles               uint32
	maxCyclesPerSample         uint32
	cyclesSinceRender          uint32
	sampleFraction             uint32
	quickFractionMultiplyCache [quickMultiplyCount]uint32

	bandLimited   [nChannels]bandLimited
	dacDischarge  [nChannels]float64
	dacDelay      [bandLimitedWidth / 2]dacDelayEntry
	dacDelayPos   uint8
	channelMuted  [nChannels]bool
	edgeTriggered [nChannels]bool

	highpassMode      int
	highpassRate      float64
	highpassDiffLeft  float64
	highpassDiffRight float64

	sampleCallback func(Sample)

	squareSweepDisableStepping bool
}

func (bl *bandLimited) update(input Sample, phase uint32) {
	if input.packed() == bl.input.packed() {
		return
	}
	delay := phase / bandLimitedPhases
	phase &= bandLimitedPhases - 1
	dl := int32(input.Left) - int32(bl.input.Left)
	dr := int32(input.Right) - int32(bl.input.Right)
	bl.input = input
	steps := &bandLimitedSteps[phase]
	for i := uint32(0); i < bandLimitedWidth; i++ {
		offset := (i + uint32(bl.pos) + delay) & (bandLimitedWidth*2 - 1)
		bl.buffer[offset].left += dl * steps[i]
		bl.buffer[offset].right += dr * steps[i]
	}
}

func (bl *bandLimited) updateUnfiltered(input Sample, delay uint32) {
	if input.packed() == bl.input.packed() {
		return
	}
	dl := int32(input.Left) - int32(bl.input.Left)
	dr := int32(input.Right) - int32(bl.input.Right)
	bl.input = input
	offset := (uint32(bl.pos) + delay) & (bandLimitedWidth*2 - 1)
	bl.buffer[offset].left += dl * bandLimitedOne
	bl.buffer[offset].right += dr * bandLimitedOne
}

func absInt(x int32) int32 {
	if x < 0 {
		return -x
	}
	return x
}

func (bl *bandLimited) read(multiplier uint32) Sample {
	bl.output.left += bl.buffer[bl.pos].left
	bl.output.right += bl.buffer[bl.pos].right
	bl.buffer[bl.pos] = stereo32{}
	bl.pos = (bl.pos + 1) & (bandLimitedWidth*2 - 1)

	// int32 * uint32 is evaluated in unsigned arithmetic in C.
	var out Sample
	out.Left = int16(uint32(bl.output.left) * multiplier / bandLimitedOne)
	out.Right = int16(uint32(bl.output.right) * multiplier / bandLimitedOne)

	if absInt(int32(out.Left)-int32(bl.lastOutput.Left)) > 4 {
		bl.silenceDetection = 0
		bl.lastOutput = out
		return out
	}
	if absInt(int32(out.Right)-int32(bl.lastOutput.Right)) > 4 {
		bl.silenceDetection = 0
		bl.lastOutput = out
		return out
	}
	if bl.silenceDetection == 4000 {
		out = bl.lastOutput
	} else {
		bl.silenceDetection++
	}
	return out
}

func (gb *GB) sampleFractionMultiply(multiplier uint32) uint32 {
	if multiplier == 0 {
		return 0
	}
	if multiplier < quickMultiplyCount+1 {
		return gb.apuOutput.quickFractionMultiplyCache[multiplier-1]
	}
	return gb.apuOutput.quickFractionMultiplyCache[0] * multiplier
}

var duties = [32]uint8{
	0, 0, 0, 0, 0, 0, 0, 1,
	1, 0, 0, 0, 0, 0, 0, 1,
	1, 0, 0, 0, 0, 1, 1, 1,
	0, 1, 1, 1, 1, 1, 1, 0,
}

func (gb *GB) isDACEnabled(index int) bool {
	if gb.model > ModelCGBE {
		return true
	}
	switch index {
	case chSquare1:
		return gb.io[ioNR12]&0xF8 != 0
	case chSquare2:
		return gb.io[ioNR22]&0xF8 != 0
	case chWave:
		return gb.apu.waveChannel.enable
	case chNoise:
		return gb.io[ioNR42]&0xF8 != 0
	}
	return false
}

func (gb *GB) updateSampleInternal(index int, value int8, cyclesOffset uint32, forceUpdate bool) {
	if !forceUpdate && value == 0 && gb.apu.samples[index] == 0 {
		return
	}
	if !gb.isDACEnabled(index) {
		value = int8(gb.apu.samples[index])
	} else {
		gb.apu.samples[index] = uint8(value)
	}

	if gb.apuOutput.sampleRate != 0 {
		rightVolume := int32(0)
		if gb.io[ioNR51]&(1<<index) != 0 {
			rightVolume = int32(gb.io[ioNR50]&7) + 1
		}
		leftVolume := int32(0)
		if gb.io[ioNR51]&(0x10<<index) != 0 {
			leftVolume = int32((gb.io[ioNR50]>>4)&7) + 1
		}
		var output Sample
		if !gb.apuOutput.channelMuted[index] {
			v := 0xF - int32(value)*2
			output = Sample{int16(v * leftVolume), int16(v * rightVolume)}
		}
		if gb.apuOutput.maxCyclesPerSample == 1 {
			gb.apuOutput.bandLimited[index].updateUnfiltered(output, cyclesOffset)
		} else {
			gb.apuOutput.bandLimited[index].update(output,
				(((gb.apuOutput.sampleFraction+gb.sampleFractionMultiply(cyclesOffset))>>8)*bandLimitedPhases)>>20)
		}
	}
}

func (gb *GB) updateSample(index int, value int8, cyclesOffset uint32) {
	gb.updateSampleInternal(index, value, cyclesOffset, false)
}

func smooth(x float64) float64 {
	return float64(3*x*x) - float64(2*x*x*x)
}

func (gb *GB) render() {
	var output Sample
	enabledDacs := uint8(0)
	delayDac := !gb.isCGB && gb.apuOutput.maxCyclesPerSample != 1

	for i := 0; i < nChannels; i++ {
		multiplier := float64(chStep)
		if gb.model <= ModelCGBE {
			if !gb.isDACEnabled(i) {
				gb.apuOutput.dacDischarge[i] -= float64(dacDecaySpeed) / float64(gb.apuOutput.sampleRate)
				if gb.apuOutput.dacDischarge[i] < 0 {
					multiplier = 0
					gb.apuOutput.dacDischarge[i] = 0
				} else {
					multiplier *= smooth(gb.apuOutput.dacDischarge[i])
				}
			} else {
				gb.apuOutput.dacDischarge[i] += float64(dacAttackSpeed) / float64(gb.apuOutput.sampleRate)
				if gb.apuOutput.dacDischarge[i] > 1 {
					gb.apuOutput.dacDischarge[i] = 1
				} else {
					multiplier *= smooth(gb.apuOutput.dacDischarge[i])
				}
			}
		}
		enabledDacs |= b2u8(gb.isDACEnabled(i)) << i

		if delayDac {
			slot := &gb.apuOutput.dacDelay[gb.apuOutput.dacDelayPos]
			delayed := slot.multiplier[i]
			slot.multiplier[i] = uint8(multiplier)
			multiplier = float64(delayed)
		}
		channelOutput := gb.apuOutput.bandLimited[i].read(uint32(multiplier))
		output.Left += channelOutput.Left
		output.Right += channelOutput.Right
	}
	if delayDac {
		slot := &gb.apuOutput.dacDelay[gb.apuOutput.dacDelayPos]
		delayed := slot.enabled
		slot.enabled = enabledDacs
		enabledDacs = delayed
		gb.apuOutput.dacDelayPos = (gb.apuOutput.dacDelayPos + 1) % (bandLimitedWidth / 2)
	}
	gb.apuOutput.cyclesSinceRender = 0
	if gb.apuOutput.sampleFraction < 1<<28 {
		gb.apuOutput.sampleFraction = 0
	} else {
		gb.apuOutput.sampleFraction -= 1 << 28
	}

	var filtered Sample
	if gb.isCGB || enabledDacs != 0 {
		if gb.apuOutput.highpassMode != highpassOff {
			filtered = Sample{
				int16(int32(output.Left) - int32(int16(int32(gb.apuOutput.highpassDiffLeft)))),
				int16(int32(output.Right) - int32(int16(int32(gb.apuOutput.highpassDiffRight)))),
			}
		} else {
			filtered = output
		}
		switch gb.apuOutput.highpassMode {
		case highpassOff:
			gb.apuOutput.highpassDiffLeft = 0
			gb.apuOutput.highpassDiffRight = 0
		case highpassAccurate:
			ol := float64(output.Left)
			or := float64(output.Right)
			gb.apuOutput.highpassDiffLeft = ol - float64((ol-gb.apuOutput.highpassDiffLeft)*gb.apuOutput.highpassRate)
			gb.apuOutput.highpassDiffRight = or - float64((or-gb.apuOutput.highpassDiffRight)*gb.apuOutput.highpassRate)
		default:
			panic("highpass mode not supported by this port")
		}
	}
	gb.apuOutput.sampleCallback(filtered)
}

func (gb *GB) updateSquareSample(index int, cycles uint32) {
	if gb.apu.squareChannels[index].sampleSurpressed {
		return
	}
	reg := ioNR11
	if index != chSquare1 {
		reg = ioNR21
	}
	duty := gb.io[reg] >> 6
	var output bool
	if !gb.isCGB {
		output = gb.apu.squareDutyOutput[index]
	} else {
		output = duties[gb.apu.squareChannels[index].currentSampleIndex+duty*8] != 0
	}
	v := int8(0)
	if output {
		v = int8(gb.apu.squareChannels[index].currentVolume)
	}
	gb.updateSample(index, v, cycles)
}

func (gb *GB) updateWaveSample(cycles uint32) {
	w := &gb.apu.waveChannel
	if w.currentSampleIndex&1 != 0 {
		gb.updateSample(chWave, int8((w.currentSampleByte&0xF)>>w.shift), cycles)
	} else {
		gb.updateSample(chWave, int8((w.currentSampleByte>>4)>>w.shift), cycles)
	}
}

func setEnvelopeClock(clock *envelopeClock, value, direction bool, volume uint8) {
	if clock.clock == value {
		return
	}
	if value {
		clock.clock = true
		clock.shouldLock = (volume == 0xF && direction) || (volume == 0 && !direction)
	} else {
		clock.clock = false
		clock.locked = clock.locked || clock.shouldLock
	}
}

func nrx2GlitchInner(volume *uint8, value, oldValue uint8, countdown *uint8, lock *envelopeClock) {
	if lock.clock {
		*countdown = value & 7
	}
	shouldTick := value&7 != 0 && oldValue&7 == 0 && !lock.locked
	shouldInvert := (value&8)^(oldValue&8) != 0

	if value&0xF == 8 && oldValue&0xF == 8 && !lock.locked {
		shouldTick = true
	}
	if shouldInvert {
		if value&8 != 0 {
			if oldValue&7 == 0 && !lock.locked {
				*volume ^= 0xF
			} else {
				*volume = 0xE - *volume
				*volume &= 0xF
			}
			shouldTick = false
		} else {
			*volume = 0x10 - *volume
			*volume &= 0xF
		}
	}
	if shouldTick {
		if value&8 != 0 {
			*volume++
		} else {
			*volume--
		}
		*volume &= 0xF
	} else if value&7 == 0 && lock.clock {
		setEnvelopeClock(lock, false, false, 0)
	}
}

func (gb *GB) nrx2Glitch(volume *uint8, value, oldValue uint8, countdown *uint8, lock *envelopeClock) {
	if gb.model <= modelCGBC {
		nrx2GlitchInner(volume, 0xFF, oldValue, countdown, lock)
		nrx2GlitchInner(volume, value, 0xFF, countdown, lock)
	} else {
		nrx2GlitchInner(volume, value, oldValue, countdown, lock)
	}
}

func (gb *GB) tickSquareEnvelope(index int) {
	sq := &gb.apu.squareChannels[index]
	setEnvelopeClock(&sq.envelopeClock, false, false, 0)
	if sq.envelopeClock.locked {
		return
	}
	reg := ioNR12
	if index != chSquare1 {
		reg = ioNR22
	}
	nrx2 := gb.io[reg]
	if nrx2&7 == 0 {
		return
	}
	if gb.cgbDoubleSpeed {
		if index == chSquare1 {
			gb.apu.pcmMask[0] &= gb.apu.squareChannels[chSquare1].currentVolume | 0xF1
		} else {
			mask := uint8(0x3F)
			if gb.model == modelCGB0 {
				if gb.apu.squareChannels[chSquare2].currentVolume == 1 && gb.io[ioNR22]&8 != 0 {
					mask = 0x1F
				}
			}
			gb.apu.pcmMask[0] &= (gb.apu.squareChannels[chSquare2].currentVolume << 4) | mask
		}
	}
	setEnvelopeClock(&sq.envelopeClock, false, false, 0)
	if nrx2&8 != 0 {
		sq.currentVolume++
	} else {
		sq.currentVolume--
	}
	if gb.apu.isActive[index] {
		gb.updateSquareSample(index, 0)
	}
}

func (gb *GB) tickNoiseEnvelope() {
	n := &gb.apu.noiseChannel
	setEnvelopeClock(&n.envelopeClock, false, false, 0)
	if n.envelopeClock.locked {
		return
	}
	nr42 := gb.io[ioNR42]
	if nr42&7 == 0 {
		return
	}
	if gb.cgbDoubleSpeed {
		gb.apu.pcmMask[1] &= (n.currentVolume << 4) | 0x1F
	}
	if nr42&8 != 0 {
		n.currentVolume++
	} else {
		n.currentVolume--
	}
	if gb.apu.isActive[chNoise] {
		v := int8(0)
		if n.lfsr&1 != 0 {
			v = int8(n.currentVolume)
		}
		gb.updateSample(chNoise, v, 0)
	}
}

func (gb *GB) sweepCalculationDone(cycles uint32) {
	if gb.apu.channel1RestartHold == 0 {
		gb.apu.shadowSweepSampleLength = gb.apu.squareChannels[chSquare1].sampleLength
	}
	if gb.io[ioNR10]&8 != 0 {
		gb.apu.sweepLengthAddend ^= 0x7FF
	}
	if int(gb.apu.shadowSweepSampleLength)+int(gb.apu.sweepLengthAddend) > 0x7FF && gb.io[ioNR10]&8 == 0 {
		gb.apu.isActive[chSquare1] = false
		gb.updateSample(chSquare1, 0, uint32(int32(gb.apu.squareSweepCalculateCountdown)*2-int32(cycles)))
	}
	gb.apu.channel1CompletedAddend = gb.apu.sweepLengthAddend
}

func (gb *GB) triggerSweepCalculation() {
	if gb.io[ioNR10]&0x70 != 0 && gb.apu.squareSweepCountdown == 7 {
		if gb.io[ioNR10]&0x07 != 0 {
			gb.apu.squareChannels[chSquare1].sampleLength =
				gb.apu.sweepLengthAddend + gb.apu.shadowSweepSampleLength + uint16(b2u8(gb.io[ioNR10]&0x8 != 0))
			gb.apu.squareChannels[chSquare1].sampleLength &= 0x7FF
		}
		if gb.apu.channel1RestartHold == 0 {
			gb.apu.sweepLengthAddend = gb.apu.squareChannels[chSquare1].sampleLength
			gb.apu.sweepLengthAddend >>= gb.io[ioNR10] & 7
		}
		gb.apu.squareSweepCalculateCountdown = gb.io[ioNR10] & 0x7
		gb.apu.squareSweepCalculateCountdownReloadTimer = 1 + gb.apu.lfDiv
		if !gb.cgbDoubleSpeed && gb.duringDivWrite {
			gb.apu.squareSweepCalculateCountdownReloadTimer = 1
		}
		gb.apu.unshiftedSweep = gb.io[ioNR10]&0x7 == 0
		gb.apu.squareSweepCountdown = ((gb.io[ioNR10] >> 4) & 7) ^ 7
		if gb.apu.squareSweepCalculateCountdown == 0 {
			gb.apu.squareSweepInstantCalculationDone = true
		}
	}
}

// apuDelayedEnvelopeTick is GB_apu_delayed_envelope_tick.
func (gb *GB) apuDelayedEnvelopeTick() {
	gb.apu.pendingEnvelopeTick = false
	if !gb.apu.globalEnable {
		return
	}
	gb.apuRun(true)
	gb.apu.pcmMask[0] = 0xFF
	gb.apu.pcmMask[1] = 0xFF
	for i := chSquare1; i <= chSquare2; i++ {
		if gb.apu.squareChannels[i].envelopeClock.clock {
			gb.tickSquareEnvelope(i)
		}
	}
	if gb.apu.noiseChannel.envelopeClock.clock {
		gb.tickNoiseEnvelope()
	}
}

// apuDivEvent is GB_apu_div_event.
func (gb *GB) apuDivEvent() {
	gb.apuRun(true)
	gb.apu.pcmMask[0] = 0xFF
	gb.apu.pcmMask[1] = 0xFF
	if !gb.apu.globalEnable {
		return
	}
	if gb.apu.skipDivEvent == skipDivEventSkip {
		gb.apu.skipDivEvent = skipDivEventSkipped
		return
	}
	if gb.apu.skipDivEvent == skipDivEventSkipped {
		gb.apu.skipDivEvent = skipDivEventInactive
	} else {
		gb.apu.divDivider++
	}

	if gb.apu.divDivider&7 == 7 {
		for i := chSquare1; i <= chSquare2; i++ {
			if !gb.apu.squareChannels[i].envelopeClock.clock {
				gb.apu.squareChannels[i].volumeCountdown--
				gb.apu.squareChannels[i].volumeCountdown &= 7
			}
		}
		if !gb.apu.noiseChannel.envelopeClock.clock {
			gb.apu.noiseChannel.volumeCountdown--
			gb.apu.noiseChannel.volumeCountdown &= 7
		}
	}

	if gb.cgbDoubleSpeed && (gb.model == modelCGBD || gb.model == ModelCGBE) {
		gb.apu.pendingEnvelopeTick = true
	} else {
		for i := chSquare1; i <= chSquare2; i++ {
			if gb.apu.squareChannels[i].envelopeClock.clock {
				gb.tickSquareEnvelope(i)
			}
		}
		if gb.apu.noiseChannel.envelopeClock.clock {
			gb.tickNoiseEnvelope()
		}
	}

	if gb.apu.divDivider&1 == 1 {
		for i := chSquare1; i <= chSquare2; i++ {
			sq := &gb.apu.squareChannels[i]
			if sq.lengthEnabled {
				if sq.pulseLength != 0 {
					sq.pulseLength--
					if sq.pulseLength == 0 {
						gb.apu.isActive[i] = false
						gb.updateSample(i, 0, 0)
					}
				}
			}
		}
		w := &gb.apu.waveChannel
		if w.lengthEnabled {
			if w.pulseLength != 0 {
				w.pulseLength--
				if w.pulseLength == 0 {
					gb.apu.isActive[chWave] = false
					gb.updateSample(chWave, 0, 0)
				}
			}
		}
		n := &gb.apu.noiseChannel
		if n.lengthEnabled {
			if n.pulseLength != 0 {
				n.pulseLength--
				if n.pulseLength == 0 {
					gb.apu.isActive[chNoise] = false
					gb.updateSample(chNoise, 0, 0)
				}
			}
		}
	}

	if gb.apu.divDivider&3 == 3 {
		gb.apu.squareSweepCountdown++
		gb.apu.squareSweepCountdown &= 7
		gb.triggerSweepCalculation()
	}
}

// apuDivSecondaryEvent is GB_apu_div_secondary_event.
func (gb *GB) apuDivSecondaryEvent() {
	gb.apuRun(true)
	gb.apu.pcmMask[0] = 0xFF
	gb.apu.pcmMask[1] = 0xFF
	if !gb.apu.globalEnable {
		return
	}
	for i := chSquare1; i <= chSquare2; i++ {
		reg := ioNR12
		if i != chSquare1 {
			reg = ioNR22
		}
		nrx2 := gb.io[reg]
		sq := &gb.apu.squareChannels[i]
		if gb.apu.isActive[i] && sq.volumeCountdown == 0 {
			sq.volumeCountdown = nrx2 & 7
			setEnvelopeClock(&sq.envelopeClock, sq.volumeCountdown != 0, nrx2&8 != 0, sq.currentVolume)
		}
	}
	n := &gb.apu.noiseChannel
	if gb.apu.isActive[chNoise] && n.volumeCountdown == 0 {
		n.volumeCountdown = gb.io[ioNR42] & 7
		setEnvelopeClock(&n.envelopeClock, n.volumeCountdown != 0, gb.io[ioNR42]&8 != 0, n.currentVolume)
	}
}

func (gb *GB) updateLfsr(cyclesOffset uint32) {
	n := &gb.apu.noiseChannel
	n.currentLfsrSample = n.lfsr&1 != 0
	if gb.apu.isActive[chNoise] {
		v := int8(0)
		if n.currentLfsrSample {
			v = int8(n.currentVolume)
		}
		gb.updateSample(chNoise, v, cyclesOffset)
	}
}

func (gb *GB) lfsrFeedback() bool {
	l := gb.apu.noiseChannel.lfsr
	return (l^(l>>1)^1)&1 != 0
}

func (gb *GB) shiftLfsrWithFeedback(cyclesOffset uint32, newHighBit bool) {
	n := &gb.apu.noiseChannel
	gb.apu.lfsrBit7BeforeStep = n.lfsr&0x80 != 0
	highBitMask := uint16(0x4000)
	if n.narrow {
		highBitMask = 0x4040
	}
	n.lfsr >>= 1
	if newHighBit {
		n.lfsr |= highBitMask
	} else {
		n.lfsr &^= highBitMask
	}
	gb.updateLfsr(cyclesOffset)
	gb.apu.lfsrSteppedInNarrow = n.narrow
}

func (gb *GB) stepLfsr(cyclesOffset uint32) {
	gb.shiftLfsrWithFeedback(cyclesOffset, gb.lfsrFeedback())
}

func (gb *GB) clockLfsr(cyclesOffset uint32) {
	if !gb.isCGB {
		gb.shiftLfsrWithFeedback(cyclesOffset, gb.apu.noiseFeedbackLatch)
	} else {
		gb.shiftLfsrWithFeedback(cyclesOffset, gb.lfsrFeedback())
	}
}

func (gb *GB) readWaveSampleBus() uint8 {
	if !gb.isCGB && !gb.apu.isActive[chWave] && gb.apu.waveChannel.enable && gb.apu.waveChannel.pulsed {
		return 0xFF
	}
	return gb.io[ioWavStart+int(gb.addressBus&0xF)]
}

var edgeSampleIndex = [4]uint8{7, 7, 5, 1}

// apuRun is GB_apu_run.
func (gb *GB) apuRun(force bool) {
	clockRate := gb.clockRate
	origForce := force

restart:
	cycles := gb.apu.apuCycles

	if force ||
		uint32(cycles)+gb.apuOutput.cyclesSinceRender >= gb.apuOutput.maxCyclesPerSample ||
		gb.apuOutput.sampleCycles >= clockRate ||
		(gb.apu.squareSweepCalculateCountdown != 0 || gb.apu.channel1RestartHold != 0 || gb.apu.squareSweepCalculateCountdownReloadTimer != 0) ||
		(gb.model <= ModelCGBE && (gb.apu.waveChannel.buggedReadCountdown != 0 || (gb.apu.waveChannel.enable && gb.apu.waveChannel.pulsed))) {
		force = true
	}
	if !force {
		return
	}

	for uint32(cycles)+gb.apuOutput.cyclesSinceRender > gb.apuOutput.maxCyclesPerSample {
		if gb.apuOutput.cyclesSinceRender > gb.apuOutput.maxCyclesPerSample {
			break
		}
		gb.apu.apuCycles = uint16(gb.apuOutput.maxCyclesPerSample - gb.apuOutput.cyclesSinceRender)
		if gb.apu.apuCycles != 0 {
			cycles -= gb.apu.apuCycles
			gb.apuRun(true)
			if !origForce {
				force = false
				gb.apu.apuCycles = cycles
				goto restart
			}
			continue
		}
		if gb.apuOutput.sampleCycles >= clockRate {
			gb.apuOutput.sampleCycles -= clockRate
			gb.render()
		}
		break
	}

	gb.apu.apuCycles = 0
	if cycles == 0 {
		for gb.apuOutput.sampleCycles >= clockRate {
			gb.apuOutput.sampleCycles -= clockRate
			gb.render()
		}
		return
	}

	if gb.apu.waveChannel.buggedReadCountdown != 0 {
		cyclesLeft := cycles
		for cyclesLeft != 0 {
			cyclesLeft--
			gb.apu.waveChannel.buggedReadCountdown--
			if gb.apu.waveChannel.buggedReadCountdown == 0 {
				gb.apu.waveChannel.currentSampleByte = gb.readWaveSampleBus()
				if gb.apu.isActive[chWave] {
					gb.updateWaveSample(0)
				}
				break
			}
		}
	}

	startCh4 := false
	if !gb.stopped || gb.isCGB {
		n := &gb.apu.noiseChannel
		if n.dmgDelayedStart != 0 {
			if uint16(n.dmgDelayedStart) == cycles {
				n.dmgDelayedStart = 0
				startCh4 = true
			} else if uint16(n.dmgDelayedStart) > cycles {
				n.dmgDelayedStart -= uint8(cycles)
			} else {
				cycles -= uint16(n.dmgDelayedStart)
				gb.apu.apuCycles = uint16(n.dmgDelayedStart)
				gb.apuRun(true)
			}
		}
		gb.apu.lfDiv ^= uint8(cycles & 1)
		n.alignment += uint8(cycles)

		sweepCycles := uint32(cycles / 2)
		if cycles&1 != 0 && gb.apu.lfDiv == 0 {
			sweepCycles++
		}

		if uint32(gb.apu.squareSweepCalculateCountdownReloadTimer) > sweepCycles {
			gb.apu.squareSweepCalculateCountdownReloadTimer -= uint8(sweepCycles)
			sweepCycles = 0
		} else {
			if gb.apu.squareSweepCalculateCountdownReloadTimer != 0 && gb.apu.squareSweepCalculateCountdown == 0 && gb.apu.squareSweepInstantCalculationDone {
				gb.sweepCalculationDone(uint32(cycles))
			}
			gb.apu.squareSweepInstantCalculationDone = false
			sweepCycles -= uint32(gb.apu.squareSweepCalculateCountdownReloadTimer)
			gb.apu.squareSweepCalculateCountdownReloadTimer = 0
		}

		if gb.apu.squareSweepCalculateCountdown != 0 &&
			(gb.io[ioNR10]&7 != 0 || gb.apu.unshiftedSweep) {
			if uint32(gb.apu.squareSweepCalculateCountdown) > sweepCycles {
				gb.apu.squareSweepCalculateCountdown -= uint8(sweepCycles)
			} else {
				gb.apu.squareSweepCalculateCountdown = 0
				gb.sweepCalculationDone(uint32(cycles))
			}
		}

		if gb.apu.channel1RestartHold != 0 {
			if uint16(gb.apu.channel1RestartHold) > cycles {
				gb.apu.channel1RestartHold -= uint8(cycles)
			} else {
				gb.apu.channel1RestartHold = 0
			}
		}

		for i := chSquare1; i <= chSquare2; i++ {
			if gb.apu.isActive[i] || (!gb.isCGB && gb.apu.squareClockActive[i]) {
				sq := &gb.apu.squareChannels[i]
				cyclesLeft := cycles
				if sq.delay != 0 {
					if uint16(sq.delay) < cyclesLeft {
						sq.delay = 0
					} else {
						sq.delay -= uint8(cyclesLeft)
					}
				}
				for cyclesLeft > sq.sampleCountdown {
					cyclesLeft -= sq.sampleCountdown + 1
					sq.sampleCountdown = (sq.sampleLength^0x7FF)*2 + 1
					sq.currentSampleIndex++
					sq.currentSampleIndex &= 7
					reg := ioNR11
					if i != chSquare1 {
						reg = ioNR21
					}
					duty := gb.io[reg] >> 6
					gb.apu.squareDutyOutput[i] = duties[sq.currentSampleIndex+duty*8] != 0
					sq.sampleSurpressed = false
					if cyclesLeft == 0 && gb.apu.samples[i] == 0 {
						if i == chSquare1 {
							gb.apu.pcmMask[0] &= 0xF0
						} else {
							gb.apu.pcmMask[0] &= 0x0F
						}
					}
					sq.didTick = true
					if gb.apu.isActive[i] {
						gb.updateSquareSample(i, uint32(cycles-cyclesLeft))
					}
					if sq.currentSampleIndex == edgeSampleIndex[duty] {
						gb.apuOutput.edgeTriggered[i] = true
					}
				}
				sq.justReloaded = cyclesLeft == 0
				if cyclesLeft != 0 {
					sq.sampleCountdown -= cyclesLeft
				}
			}
		}

		w := &gb.apu.waveChannel
		w.waveFormJustRead = false
		if gb.apu.isActive[chWave] {
			cyclesLeft := cycles
			for cyclesLeft > w.sampleCountdown {
				cyclesLeft -= w.sampleCountdown + 1
				w.sampleCountdown = w.sampleLength ^ 0x7FF
				w.currentSampleIndex++
				w.currentSampleIndex &= 0x1F
				w.currentSampleByte = gb.io[ioWavStart+int(w.currentSampleIndex>>1)]
				gb.updateWaveSample(uint32(cycles - cyclesLeft))
				w.waveFormJustRead = true
				if w.currentSampleIndex == 0 {
					gb.apuOutput.edgeTriggered[chWave] = true
				}
			}
			if cyclesLeft != 0 {
				w.sampleCountdown -= cyclesLeft
				w.waveFormJustRead = false
			}
		} else if w.enable && w.pulsed && gb.model <= ModelCGBE {
			cyclesLeft := cycles
			for cyclesLeft > w.sampleCountdown {
				cyclesLeft -= w.sampleCountdown + 1
				w.sampleCountdown = w.sampleLength ^ 0x7FF
				if cyclesLeft != 0 {
					w.currentSampleByte = gb.readWaveSampleBus()
				} else {
					w.buggedReadCountdown = 1
				}
			}
			if cyclesLeft != 0 {
				w.sampleCountdown -= cyclesLeft
			}
			if w.sampleCountdown == 0 {
				w.buggedReadCountdown = 2
			}
		}

		if gb.apu.noiseCounterActive || gb.apu.noiseBackgroundCounterActive {
			cyclesLeft := cycles
			divisor := uint32(gb.io[ioNR43]&0x07) << 2
			if divisor == 0 {
				divisor = 2
			}
			if n.counterCountdown == 0 {
				n.counterCountdown = uint8(divisor)
			}
			for cyclesLeft >= uint16(n.counterCountdown) {
				cyclesLeft -= uint16(n.counterCountdown)
				n.counterCountdown = uint8(divisor)
				mask := uint16(1) << (gb.io[ioNR43] >> 4)
				oldBit := n.counter&mask != 0
				n.counter++
				n.counter &= 0x3FFF
				n.didStepCounter = true
				newBit := n.counter&mask != 0

				if !gb.isCGB && oldBit && !newBit && gb.apu.isActive[chNoise] {
					gb.apu.noiseFeedbackLatch = gb.lfsrFeedback()
				}
				if newBit && !oldBit && gb.apu.isActive[chNoise] {
					if cyclesLeft == 0 && gb.apu.samples[chNoise] == 0 && !gb.cgbDoubleSpeed {
						gb.apu.pcmMask[1] &= 0x0F
					}
					gb.clockLfsr(uint32(cycles - cyclesLeft))
				}
			}
			if cyclesLeft != 0 {
				if gb.apu.noiseCounterActive || gb.apu.noiseBackgroundCounterActive {
					n.counterCountdown -= uint8(cyclesLeft)
					n.countdownReloaded = false
				}
			} else {
				n.countdownReloaded = true
				gb.apuOutput.edgeTriggered[chNoise] = true
			}
		}
	}

	if gb.apuOutput.sampleRate != 0 {
		gb.apuOutput.cyclesSinceRender += uint32(cycles)
		gb.apuOutput.sampleFraction += gb.sampleFractionMultiply(uint32(cycles))
		if gb.apuOutput.sampleCycles >= clockRate {
			gb.apuOutput.sampleCycles -= clockRate
			gb.render()
		}
	}
	if startCh4 {
		gb.apuWrite(ioNR44, gb.io[ioNR44]|0x80)
	}
}

// apuInit is GB_apu_init.
func (gb *GB) apuInit() {
	gb.apu = apuState{}
	gb.apu.apuCyclesIn2MHz = true
	gb.apu.lfDiv = 1
	gb.apu.waveChannel.shift = 4
	mask := uint16(0x1000)
	if gb.cgbDoubleSpeed {
		mask = 0x2000
	}
	if gb.divCounter&mask != 0 {
		gb.apu.skipDivEvent = skipDivEventSkip
		gb.apu.divDivider = 1
	}
	gb.apu.squareChannels[chSquare1].sampleCountdown = 0xFFFF
	gb.apu.squareChannels[chSquare2].sampleCountdown = 0xFFFF
}

var apuReadMask = [ioWavEnd - ioNR10 + 1]uint8{
	0x80, 0x3F, 0x00, 0xFF, 0xBF,
	0xFF, 0x3F, 0x00, 0xFF, 0xBF,
	0x7F, 0xFF, 0x9F, 0xFF, 0xBF,
	0xFF, 0xFF, 0x00, 0x00, 0xBF,
	0x00, 0x00, 0x70, 0xFF, 0xFF,
	0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF, 0xFF,
}

// apuRead is GB_apu_read.
func (gb *GB) apuRead(reg uint8) uint8 {
	gb.apuRun(true)
	if reg == ioNR52 {
		value := uint8(0)
		for i := 0; i < nChannels; i++ {
			value >>= 1
			if gb.apu.isActive[i] {
				value |= 0x8
			}
		}
		if gb.apu.globalEnable {
			value |= 0x80
		}
		value |= 0x70
		return value
	}
	if reg >= ioWavStart && reg <= ioWavEnd && gb.apu.isActive[chWave] {
		if !gb.isCGB && !gb.apu.waveChannel.waveFormJustRead {
			return 0xFF
		}
		if gb.model > ModelCGBE {
			return 0xFF
		}
		reg = ioWavStart + gb.apu.waveChannel.currentSampleIndex/2
	}
	return gb.io[reg] | apuReadMask[reg-ioNR10]
}

func (gb *GB) nr10WriteGlitch(value uint8) {
	if gb.model <= modelCGBC {
		if gb.apu.squareSweepCalculateCountdownReloadTimer == 1 && gb.apu.lfDiv == 0 {
			if gb.cgbDoubleSpeed {
				corruption := [8]uint8{7, 7, 5, 7, 3, 3, 5, 7}
				gb.apu.squareSweepCalculateCountdown = corruption[gb.apu.squareSweepCalculateCountdown&7]
			}
		} else if gb.apu.squareSweepCalculateCountdownReloadTimer > 1 {
			if gb.cgbDoubleSpeed {
				gb.apu.squareSweepCalculateCountdown = value & 7
			}
		} else if gb.apu.squareSweepCalculateCountdown != 0 {
			shouldZombieStep := false
			if gb.io[ioNR10]&7 == 0 {
				shouldZombieStep = (gb.apu.lfDiv ^ b2u8(gb.cgbDoubleSpeed)) != 0
			} else if gb.cgbDoubleSpeed && gb.apu.squareSweepCalculateCountdown == 1 {
				shouldZombieStep = true
			}
			if shouldZombieStep {
				gb.apu.squareSweepCalculateCountdown--
				if gb.apu.squareSweepCalculateCountdown <= 1 {
					gb.apu.squareSweepCalculateCountdown = 0
					gb.sweepCalculationDone(0)
				}
			}
		}
	} else {
		if gb.apu.squareSweepCalculateCountdownReloadTimer == 2 {
			gb.apu.squareSweepCalculateCountdown = value & 0x7
			if gb.apu.squareSweepCalculateCountdown == 0 {
				gb.apu.squareSweepCalculateCountdownReloadTimer = 0
			}
		}
		if value&7 != 0 && gb.io[ioNR10]&7 == 0 && gb.apu.lfDiv == 0 && gb.apu.squareSweepCalculateCountdown > 1 {
			gb.apu.squareSweepCalculateCountdown--
			if gb.apu.squareSweepCalculateCountdown == 0 {
				gb.sweepCalculationDone(0)
			}
		}
	}
}

func (gb *GB) prepareNoiseStart() {
	n := &gb.apu.noiseChannel
	if !gb.isCGB {
		gb.apu.noiseFeedbackLatch = false
	}
	gb.apu.noiseCounterActive = gb.io[ioNR42]&0xF8 != 0
	wasStartedWithDacDisabled := gb.apu.noiseStartedWithDacDisabled
	gb.apu.noiseStartedWithDacDisabled = !gb.apu.noiseCounterActive
	divisor := uint32(gb.io[ioNR43] & 0x07)
	wasBackgroundCounting := gb.apu.noiseBackgroundCounterActive
	gb.apu.noiseBackgroundCounterActive = true
	instantStep := false
	div1Glitch := false

	if divisor > 1 && n.counterCountdown == 1 {
		n.counter++
		n.counter &= 0x3FFF
	} else if divisor > 1 && n.counterCountdown == 2 && gb.apu.isActive[chNoise] && gb.model <= modelCGBC && gb.cgbDoubleSpeed {
		n.counter++
		n.counter &= 0x3FFF
	} else if n.counterCountdown == 2 && n.alignment&3 == 0 && gb.apu.isActive[chNoise] {
		if divisor == 0 {
			divisor = 8
		} else if divisor == 1 {
			if !n.didStepCounter {
				div1Glitch = true
			}
			mask := uint16(1) << (gb.io[ioNR43] >> 4)
			oldBit := n.counter&mask != 0
			n.counter++
			n.counter &= 0x3FFF
			newBit := n.counter&mask != 0
			if newBit && !oldBit {
				instantStep = true
			}
		}
	}
	if divisor == 0 {
		n.counterCountdown = 6
	} else {
		n.counterCountdown = uint8(divisor*4 + 6)
	}
	if n.alignment&1 != 0 {
		if divisor == 0 {
			if gb.model <= modelCGBC {
				n.counterCountdown++
			} else if wasBackgroundCounting {
				n.counterCountdown--
			} else {
				n.counterCountdown++
			}
		} else {
			if n.alignment&2 != 0 {
				if divisor == 1 && !gb.apu.isActive[chNoise] {
					n.counterCountdown++
				} else {
					n.counterCountdown -= 3
				}
			} else {
				n.counterCountdown--
				if divisor == 1 && gb.apu.isActive[chNoise] {
					n.counterCountdown -= 4
				}
			}
		}
	} else {
		if divisor != 0 {
			if n.alignment&2 != 0 {
				if gb.cgbDoubleSpeed && gb.model <= modelCGBC && divisor == 1 {
					n.counterCountdown += 2
				} else {
					n.counterCountdown -= 2
				}
			} else if divisor > 1 && (!gb.cgbDoubleSpeed || gb.model > modelCGBC) {
				n.counterCountdown -= 4
			} else if divisor == 1 && gb.apu.isActive[chNoise] && gb.io[ioNR43]&0xf0 == 0 {
				n.counterCountdown -= 4
			}
		} else if gb.cgbDoubleSpeed && gb.model <= modelCGBC {
			n.counterCountdown += 2
		}
	}

	if divisor > 1 {
		if !gb.apu.noiseCounterActive && n.alignment&3 == 0 {
			n.counterCountdown += 4
		}
	} else {
		if wasBackgroundCounting && !gb.apu.isActive[chNoise] && n.alignment&3 == 0 {
			if divisor == 0 {
				if wasStartedWithDacDisabled {
					n.counterCountdown += 28
				}
			} else {
				n.counterCountdown -= 4
			}
		}
	}

	if divisor == 0 && gb.model <= modelCGBC && wasBackgroundCounting && !gb.apu.isActive[chNoise] && gb.cgbDoubleSpeed {
		n.counterCountdown--
	}
	if div1Glitch {
		n.counterCountdown -= 4
	}

	if divisor == 0 && gb.apu.isActive[chNoise] && n.alignment&3 == 3 {
		n.lfsr = 0x0055
	} else {
		n.lfsr = 0
	}
	if instantStep {
		gb.stepLfsr(0)
	}
}

// Category 2 glitch map for CGB-E (octal-indexed in SameBoy).
var nr43Cat2GlitchMap = func() [64]uint8 {
	var m [64]uint8
	m[002], m[003], m[004], m[005] = 4, 2, 2, 2
	m[012], m[013], m[014], m[015] = 2, 4, 2, 2
	m[020], m[021], m[023], m[024], m[025] = 1, 2, 1, 5, 3
	m[034], m[035] = 2, 2
	m[041], m[042], m[043] = 2, 2, 2
	m[050], m[052], m[053] = 6, 2, 2
	return m
}()

// nr43Write is nr43_write for DMG-B and CGB-E (the CGB-D and AGB branches
// cannot be reached with the supported models).
func (gb *GB) nr43Write(newValue uint8) {
	n := &gb.apu.noiseChannel
	oldNarrow := n.narrow
	n.narrow = newValue&8 != 0
	old := gb.io[ioNR43]
	gb.io[ioNR43] = newValue

	if old&0xF0 == newValue&0xF0 {
		return
	}

	effectiveCounter := n.counter
	if gb.model <= modelCGBC && n.countdownReloaded {
		effectiveCounter |= (effectiveCounter - 1) & 0x3FFF
	}
	oldBit := (effectiveCounter>>(old>>4))&1 != 0
	glitchValue := (old & 0x7F) | (newValue & 0x80)
	glitchBit := (effectiveCounter>>(glitchValue>>4))&1 != 0
	newBit := (effectiveCounter>>(newValue>>4))&1 != 0

	if !gb.isCGB && oldBit && !glitchBit {
		gb.apu.noiseFeedbackLatch = gb.lfsrFeedback()
	}

	if oldBit == newBit && newBit != glitchBit {
		if newBit {
			// Category 1
			if gb.model >= ModelCGBE {
				if newValue&0x80 == 0 {
					gb.stepLfsr(0)
				} else {
					t1 := (old >> 4) & 7
					t2 := (newValue >> 4) & 7
					if int(t1^7)+int(t2) > 7 || (t1^7)&t2 != 0 {
						n.lfsr &^= 0x80
						n.lfsr |= (n.lfsr >> 1) & 0x80
						if (t1 == 0 || t1 == 4) && t2 == 3 {
							n.lfsr &= (n.lfsr >> 1) | 0x545
							gb.updateLfsr(0)
						} else if t1 == 2 && t2 == 3 {
							mask := uint16(0x555)
							if n.lfsr&0xC == 0xC {
								mask |= 8
							}
							if n.lfsr&0xC00 == 0xC00 {
								mask |= 0x800
							}
							n.lfsr &= (n.lfsr >> 1) | mask
							gb.updateLfsr(0)
						}
						if !n.narrow && oldNarrow && gb.apu.lfsrSteppedInNarrow {
							if gb.apu.lfsrBit7BeforeStep {
								n.lfsr |= 0x40
							} else {
								n.lfsr &^= 0x40
							}
						}
						if n.narrow {
							n.lfsr |= 0x4040
						} else {
							n.lfsr |= 0x4000
						}
						gb.apu.lfsrSteppedInNarrow = n.narrow
					}
				}
			} else if gb.model == modelCGBD {
				panic("CGB-D is not supported by this port")
			}
		} else {
			// Category 2
			if gb.model >= ModelCGBE {
				glitch := uint8(0)
				if newValue&0x80 != 0 {
					glitch = nr43Cat2GlitchMap[((old&0x70)>>1)|((newValue&0x70)>>4)]
				}
				switch glitch {
				case 1, 6:
					gb.stepLfsr(0)
					if glitch == 6 {
						if (n.narrow && n.lfsr&0x71 == 0x20) || n.lfsr&0x71 == 0x61 {
							n.lfsr &^= 0x20
						}
						if n.lfsr&0x7001 == 0x2000 || n.lfsr&0x7001 == 0x6001 {
							n.lfsr &^= 0x2000
						}
					}
					if n.lfsr&0x3 == 2 {
						n.lfsr &^= 2
					}
				case 2:
					prev := n.lfsr
					gb.stepLfsr(0)
					n.lfsr &= prev | 1
				case 5, 3:
					if glitch == 5 {
						if n.lfsr&0x3 == 2 {
							if n.narrow {
								n.lfsr &^= 0x4040
							} else {
								n.lfsr &^= 0x4000
							}
						}
						if n.lfsr&0x19 == 8 {
							n.lfsr &^= 8
						}
					}
					n.lfsr &^= 1
					n.lfsr |= (n.lfsr >> 1) & 1
					gb.updateLfsr(0)
					gb.apu.lfsrSteppedInNarrow = n.narrow
				case 4:
					prev := n.lfsr
					gb.stepLfsr(0)
					if n.narrow {
						n.lfsr &= prev | ^uint16(0x2022)
					} else {
						n.lfsr &= prev | ^uint16(0x2002)
					}
				default:
					gb.stepLfsr(0)
				}
			} else {
				gb.clockLfsr(0)
			}
		}
	} else if !oldBit && newBit {
		if gb.model <= modelCGBC {
			previousNarrow := n.narrow
			n.narrow = true
			gb.clockLfsr(0)
			n.narrow = previousNarrow
			if newValue&0xf0 <= 0x20 && glitchBit && effectiveCounter&8 == 0 {
				gb.stepLfsr(0)
				if n.narrow {
					n.lfsr &^= 0x4040
					n.lfsr |= (n.lfsr & 0x2020) << 1
				} else {
					n.lfsr &^= 0x4000
					n.lfsr |= (n.lfsr & 0x2000) << 1
				}
			}
		} else {
			gb.stepLfsr(0)
		}
	} else if gb.model <= modelCGBC {
		if newValue&0xf0 <= 0x20 && !glitchBit && !newBit && !oldBit && effectiveCounter&8 != 0 {
			gb.stepLfsr(0)
		}
	}
	if !gb.isCGB && glitchBit && !newBit {
		gb.apu.noiseFeedbackLatch = gb.lfsrFeedback()
	}
}

var waveShiftTable = [4]uint8{4, 0, 1, 2}
var nr43AlignTableNew = [4]uint8{2, 1, 0, 3}
var nr43AlignTableOld = [4]uint8{2, 1, 4, 3}

// apuWrite is GB_apu_write.
func (gb *GB) apuWrite(reg uint8, value uint8) {
	gb.apuRun(true)
	if !gb.apu.globalEnable && reg != ioNR52 && reg < ioWavStart && (gb.isCGB ||
		(reg != ioNR11 && reg != ioNR21 && reg != ioNR31 && reg != ioNR41)) {
		return
	}

	if reg >= ioWavStart && reg <= ioWavEnd && gb.apu.isActive[chWave] {
		if (!gb.isCGB && !gb.apu.waveChannel.waveFormJustRead) || gb.model > ModelCGBE {
			return
		}
		reg = ioWavStart + gb.apu.waveChannel.currentSampleIndex/2
	}

	reconnectDac := false
	if !gb.isCGB && (reg == ioNR12 || reg == ioNR22 || reg == ioNR30 || reg == ioNR42) {
		reconnectDac = true
		for i := 0; i < nChannels; i++ {
			reconnectDac = reconnectDac && !gb.isDACEnabled(i)
		}
	}

	switch reg {
	case ioNR50, ioNR51:
		gb.io[reg] = value
		for i := nChannels - 1; i >= 0; i-- {
			gb.updateSampleInternal(i, int8(gb.apu.samples[i]), 0, true)
		}

	case ioNR52:
		oldPulseLengths := [4]uint8{
			uint8(gb.apu.squareChannels[0].pulseLength),
			uint8(gb.apu.squareChannels[1].pulseLength),
			uint8(gb.apu.waveChannel.pulseLength),
			uint8(gb.apu.noiseChannel.pulseLength),
		}
		if value&0x80 != 0 && !gb.apu.globalEnable {
			gb.apuInit()
			gb.apu.globalEnable = true
		} else if value&0x80 == 0 && gb.apu.globalEnable {
			for i := nChannels - 1; i >= 0; i-- {
				gb.updateSample(i, 0, 0)
			}
			gb.apu = apuState{}
			for i := ioNR10; i < ioWavStart; i++ {
				gb.io[i] = 0
			}
			gb.apu.globalEnable = false
			gb.apu.apuCyclesIn2MHz = true
		}
		if !gb.isCGB && value&0x80 != 0 {
			gb.apu.squareChannels[0].pulseLength = uint16(oldPulseLengths[0])
			gb.apu.squareChannels[1].pulseLength = uint16(oldPulseLengths[1])
			gb.apu.waveChannel.pulseLength = uint16(oldPulseLengths[2])
			gb.apu.noiseChannel.pulseLength = uint16(oldPulseLengths[3])
		}

	case ioNR10:
		if gb.apu.squareSweepCalculateCountdown != 0 || gb.apu.squareSweepCalculateCountdownReloadTimer != 0 {
			gb.nr10WriteGlitch(value)
		}
		oldNegate := gb.io[ioNR10]&8 != 0
		gb.io[ioNR10] = value
		if gb.model <= modelCGBC {
			oldNegate = true
		}
		if int(gb.apu.shadowSweepSampleLength)+int(gb.apu.channel1CompletedAddend)+int(b2u8(oldNegate)) > 0x7FF &&
			value&8 == 0 {
			gb.apu.isActive[chSquare1] = false
			gb.updateSample(chSquare1, 0, 0)
		}
		gb.triggerSweepCalculation()

	case ioNR11, ioNR21:
		index := chSquare1
		if reg == ioNR21 {
			index = chSquare2
		}
		gb.apu.squareChannels[index].pulseLength = uint16(0x40 - (value & 0x3F))
		if !gb.apu.globalEnable {
			value &= 0x3F
		}

	case ioNR12, ioNR22:
		index := chSquare1
		if reg == ioNR22 {
			index = chSquare2
		}
		sq := &gb.apu.squareChannels[index]
		if value&0xF8 == 0 {
			gb.io[reg] = value
			gb.apu.isActive[index] = false
			gb.apu.squareClockActive[index] = false
			gb.updateSample(index, 0, 0)
		} else if gb.apu.isActive[index] {
			gb.nrx2Glitch(&sq.currentVolume, value, gb.io[reg], &sq.volumeCountdown, &sq.envelopeClock)
			gb.updateSquareSample(index, 0)
		}

	case ioNR13, ioNR23:
		index := chSquare1
		if reg == ioNR23 {
			index = chSquare2
		}
		sq := &gb.apu.squareChannels[index]
		sq.sampleLength &^= 0xFF
		sq.sampleLength |= uint16(value)
		if sq.justReloaded {
			sq.sampleCountdown = (sq.sampleLength^0x7FF)*2 + 1
		}

	case ioNR14, ioNR24:
		index := chSquare1
		nrx2Reg := ioNR12
		if reg == ioNR24 {
			index = chSquare2
			nrx2Reg = ioNR22
		}
		sq := &gb.apu.squareChannels[index]
		wasActive := gb.apu.isActive[index]
		if value&0x80 == 0 && gb.apu.isActive[index] && gb.io[reg]&0x7 == 7 && value&7 != 7 {
			if gb.model == ModelCGBE || gb.model == modelCGBD || sq.sampleCountdown&1 != 0 {
				if sq.didTick && sq.sampleCountdown>>1 == sq.sampleLength^0x7FF {
					sq.currentSampleIndex--
					sq.currentSampleIndex &= 7
					sq.sampleSurpressed = false
				}
			}
		}

		oldSampleLength := sq.sampleLength
		sq.sampleLength &= 0xFF
		sq.sampleLength |= uint16(value&7) << 8
		if sq.justReloaded {
			sq.sampleCountdown = (sq.sampleLength^0x7FF)*2 + 1
		}
		if value&0x80 != 0 {
			gb.apu.squareClockActive[index] = gb.io[nrx2Reg]&0xF8 != 0
			sq.envelopeClock.locked = false
			sq.envelopeClock.clock = false
			sq.didTick = false
			forceUnsurpressed := false
			if !gb.apu.isActive[index] {
				if gb.model == ModelCGBE || gb.model == modelCGBD {
					if value&4 == 0 && ((int32(sq.sampleCountdown)-int32(sq.delay))/2)&0x400 == 0 {
						sq.currentSampleIndex++
						sq.currentSampleIndex &= 0x7
						forceUnsurpressed = true
					}
				}
				if gb.model < modelCGBD && gb.cgbDoubleSpeed {
					sq.delay = 6 + gb.apu.lfDiv
				} else {
					sq.delay = 6 - gb.apu.lfDiv
				}
				sq.sampleCountdown = (sq.sampleLength^0x7FF)*2 + uint16(sq.delay)
			} else {
				extraDelay := uint8(0)
				if gb.model == ModelCGBE || gb.model == modelCGBD {
					if !sq.justReloaded && value&4 == 0 && ((int32(sq.sampleCountdown)-1-int32(sq.delay))/2)&0x400 == 0 {
						sq.currentSampleIndex++
						sq.currentSampleIndex &= 0x7
						sq.sampleSurpressed = false
					} else if sq.sampleLength == 0x7FF && oldSampleLength != 0x7FF && sq.sampleSurpressed {
						extraDelay += 2
					}
				}
				sq.delay = 4 - gb.apu.lfDiv + extraDelay
				sq.sampleCountdown = (sq.sampleLength^0x7FF)*2 + uint16(sq.delay)
			}
			sq.currentVolume = gb.io[nrx2Reg] >> 4
			if gb.apu.isActive[index] {
				gb.updateSquareSample(index, 0)
			}
			sq.volumeCountdown = gb.io[nrx2Reg] & 7

			if gb.io[nrx2Reg]&0xF8 != 0 && !gb.apu.isActive[index] {
				gb.apu.isActive[index] = true
				gb.updateSample(index, 0, 0)
				sq.sampleSurpressed = !forceUnsurpressed
			}
			if sq.pulseLength == 0 {
				sq.pulseLength = 0x40
				sq.lengthEnabled = false
			}

			if index == chSquare1 {
				gb.apu.squareSweepInstantCalculationDone = false
				gb.apu.shadowSweepSampleLength = 0
				gb.apu.channel1CompletedAddend = 0
				if gb.io[ioNR10]&7 != 0 {
					gb.apu.squareSweepCalculateCountdown = gb.io[ioNR10] & 0x7
					if (gb.apu.lfDiv^b2u8(!gb.cgbDoubleSpeed)) != 0 && gb.model <= modelCGBC {
						gb.apu.squareSweepCalculateCountdownReloadTimer = 3
					} else {
						gb.apu.squareSweepCalculateCountdownReloadTimer = 2
					}
					gb.apu.unshiftedSweep = false
					if !wasActive {
						gb.apu.squareSweepCalculateCountdownReloadTimer++
					}
					gb.apu.sweepLengthAddend = gb.apu.squareChannels[chSquare1].sampleLength
					gb.apu.sweepLengthAddend >>= gb.io[ioNR10] & 7
				} else {
					gb.apu.sweepLengthAddend = 0
				}
				hold := 2 - gb.apu.lfDiv
				if gb.isCGB && gb.model != modelCGBD {
					hold += 2
				}
				gb.apu.channel1RestartHold = hold
				gb.apu.squareSweepCountdown = ((gb.io[ioNR10] >> 4) & 7) ^ 7
			}
		}

		if (value&0x40 != 0 || (gb.isCGB && gb.model <= modelCGBB)) &&
			!sq.lengthEnabled &&
			gb.apu.divDivider&1 != 0 &&
			sq.pulseLength != 0 {
			sq.pulseLength--
			if sq.pulseLength == 0 {
				if value&0x80 != 0 {
					sq.pulseLength = 0x3F
				} else {
					gb.apu.isActive[index] = false
					gb.updateSample(index, 0, 0)
				}
			}
		}
		sq.lengthEnabled = value&0x40 != 0

	case ioNR30:
		w := &gb.apu.waveChannel
		w.enable = value&0x80 != 0
		if !w.enable {
			w.pulsed = false
			if gb.apu.isActive[chWave] {
				if w.sampleCountdown == 0 && gb.model <= ModelCGBE {
					w.currentSampleByte = gb.io[ioWavStart+int(gb.regs[regPC]&0xF)]
				} else if w.waveFormJustRead && gb.model <= modelCGBC {
					w.currentSampleByte = gb.io[ioWavStart+(ioNR30&0xF)]
				}
			}
			gb.apu.isActive[chWave] = false
			gb.updateSample(chWave, 0, 0)
		}

	case ioNR31:
		gb.apu.waveChannel.pulseLength = 0x100 - uint16(value)

	case ioNR32:
		gb.apu.waveChannel.shift = waveShiftTable[(value>>5)&3]
		if gb.apu.isActive[chWave] {
			gb.updateWaveSample(0)
		}

	case ioNR33:
		w := &gb.apu.waveChannel
		w.sampleLength &^= 0xFF
		w.sampleLength |= uint16(value)
		if w.buggedReadCountdown == 1 {
			w.sampleCountdown = w.sampleLength ^ 0x7FF
		}

	case ioNR34:
		w := &gb.apu.waveChannel
		w.sampleLength &= 0xFF
		w.sampleLength |= uint16(value&7) << 8
		if value&0x80 != 0 {
			w.pulsed = true
			if !gb.isCGB && gb.apu.isActive[chWave] && w.sampleCountdown == 0 {
				offset := int(((w.currentSampleIndex + 1) >> 1) & 0xF)
				if offset < 4 && gb.model != modelMGB {
					gb.io[ioWavStart] = gb.io[ioWavStart+offset]
				} else {
					a := gb.io[ioWavStart]
					b := gb.io[ioWavStart+(offset&^3)]
					c := gb.io[ioWavStart+offset]
					gb.io[ioWavStart+(offset&^3)] = (a & b) | (a & c) | (b & c)
					copy(gb.io[ioWavStart:ioWavStart+4], gb.io[ioWavStart+(offset&^3):ioWavStart+(offset&^3)+4])
				}
			}
			w.currentSampleIndex = 0
			if gb.apu.isActive[chWave] && w.sampleCountdown == 0 {
				w.currentSampleByte = gb.io[ioWavStart]
			}
			if w.enable {
				gb.apu.isActive[chWave] = true
				gb.updateSample(chWave, int8((w.currentSampleByte>>4)>>w.shift), 0)
			}
			w.sampleCountdown = (w.sampleLength ^ 0x7FF) + 3
			if w.pulseLength == 0 {
				w.pulseLength = 0x100
				w.lengthEnabled = false
			}
		}
		if (value&0x40 != 0 || (gb.isCGB && gb.model <= modelCGBB)) &&
			!w.lengthEnabled &&
			gb.apu.divDivider&1 != 0 &&
			w.pulseLength != 0 {
			w.pulseLength--
			if w.pulseLength == 0 {
				if value&0x80 != 0 {
					w.pulseLength = 0xFF
				} else {
					gb.apu.isActive[chWave] = false
					gb.updateSample(chWave, 0, 0)
				}
			}
		}
		w.lengthEnabled = value&0x40 != 0

	case ioNR41:
		gb.apu.noiseChannel.pulseLength = uint16(0x40 - (value & 0x3F))

	case ioNR42:
		n := &gb.apu.noiseChannel
		if value&0xF8 == 0 {
			if gb.apu.isActive[chNoise] && gb.io[ioNR43]&7 != 0 {
				if n.counterCountdown <= 2 {
					n.counter++
				}
				gb.apu.noiseBackgroundCounterActive = false
			}
			if !gb.isCGB {
				gb.apu.noiseBackgroundCounterActive = false
			}
			gb.io[reg] = value
			gb.apu.isActive[chNoise] = false
			gb.updateSample(chNoise, 0, 0)
			gb.apu.noiseCounterActive = false
		} else if gb.apu.isActive[chNoise] {
			gb.nrx2Glitch(&n.currentVolume, value, gb.io[reg], &n.volumeCountdown, &n.envelopeClock)
			v := int8(0)
			if n.currentLfsrSample {
				v = int8(n.currentVolume)
			}
			gb.updateSample(chNoise, v, 0)
		}

	case ioNR43:
		n := &gb.apu.noiseChannel
		if n.countdownReloaded {
			divisor := uint8(value&0x07) << 2
			if divisor == 0 {
				divisor = 2
			}
			extra := uint8(0)
			if divisor != 2 {
				if gb.model > modelCGBC {
					extra = nr43AlignTableNew[n.alignment&3]
				} else {
					extra = nr43AlignTableOld[n.alignment&3]
				}
			}
			n.counterCountdown = divisor + extra
		}
		if gb.model <= modelCGBC {
			if n.countdownReloaded {
				oldBit := (n.counter>>(gb.io[ioNR43]>>4))&1 != 0
				glitchBit := (n.counter>>7)&1 != 0
				newBit := (n.counter>>(value>>4))&1 != 0
				if !oldBit && newBit && glitchBit {
					previousCounter := (n.counter - 1) & 0x3FFF
					oldBit := (previousCounter>>(gb.io[ioNR43]>>4))&1 != 0
					glitchBit := (previousCounter>>7)&1 != 0
					newBit := (previousCounter>>(value>>4))&1 != 0
					if oldBit && !newBit && glitchBit {
						gb.stepLfsr(0)
					}
				}
			}
			gb.nr43Write(0xff)
		}
		gb.nr43Write(value)

	case ioNR44:
		n := &gb.apu.noiseChannel
		if value&0x80 != 0 {
			n.envelopeClock.locked = false
			n.envelopeClock.clock = false
			if !gb.isCGB && n.alignment&3 != 0 {
				n.dmgDelayedStart = 6
			} else {
				n.lfsr = 0
				gb.prepareNoiseStart()
				n.currentVolume = gb.io[ioNR42] >> 4
				n.currentLfsrSample = false
				n.volumeCountdown = gb.io[ioNR42] & 7
				n.didStepCounter = n.alignment&3 == 2
				if gb.io[ioNR42]&0xF8 != 0 {
					gb.apu.isActive[chNoise] = true
					gb.updateSample(chNoise, 0, 0)
				}
				if n.pulseLength == 0 {
					n.pulseLength = 0x40
					n.lengthEnabled = false
				}
			}
		}
		if value&0x40 != 0 &&
			!n.lengthEnabled &&
			gb.apu.divDivider&1 != 0 &&
			n.pulseLength != 0 {
			n.pulseLength--
			if n.pulseLength == 0 {
				if value&0x80 != 0 {
					n.pulseLength = 0x3F
				} else {
					gb.apu.isActive[chNoise] = false
					gb.updateSample(chNoise, 0, 0)
				}
			}
		}
		n.lengthEnabled = value&0x40 != 0
	}
	gb.io[reg] = value
	if reconnectDac {
		for i := 0; i < nChannels; i++ {
			if gb.isDACEnabled(i) {
				gb.apuOutput.dacDischarge[i] = 1
			}
		}
	}
}

// SetSampleRate is GB_set_sample_rate. The libm-dependent values come from
// spec/apu_constants.txt (see apu_constants.go) when the rate is tabulated.
func (gb *GB) SetSampleRate(sampleRate uint32) {
	gb.apuOutput.sampleRate = sampleRate
	if sampleRate != 0 {
		if c := lookupRateConstants(sampleRate, gb.clockRate); c != nil {
			gb.apuOutput.highpassRate = math.Float64frombits(c.highpassRateBits)
			gb.apuOutput.maxCyclesPerSample = c.maxCyclesPerSample
			gb.apuOutput.quickFractionMultiplyCache = c.quickFractionMultiplyCache
			return
		}
		cr := float64(gb.clockRate)
		gb.apuOutput.highpassRate = math.Pow(0.999958, cr/float64(sampleRate))
		gb.apuOutput.maxCyclesPerSample = uint32(math.Ceil(cr / 2.0 / float64(sampleRate)))
		gb.apuOutput.quickFractionMultiplyCache[0] = uint32(math.Round(float64(sampleRate) * 2.0 / cr * (1 << 28)))
		for i := uint32(1); i < quickMultiplyCount; i++ {
			gb.apuOutput.quickFractionMultiplyCache[i] = gb.apuOutput.quickFractionMultiplyCache[0] * (i + 1)
		}
	} else {
		gb.apuOutput.maxCyclesPerSample = 0x400
	}
}

// SetHighpassAccurate is GB_set_highpass_filter_mode(GB_HIGHPASS_ACCURATE).
func (gb *GB) SetHighpassAccurate() { gb.apuOutput.highpassMode = highpassAccurate }

// SetSampleCallback is GB_apu_set_sample_callback.
func (gb *GB) SetSampleCallback(f func(Sample)) { gb.apuOutput.sampleCallback = f }
