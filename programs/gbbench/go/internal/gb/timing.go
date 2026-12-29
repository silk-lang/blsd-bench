package gb

var tacTriggerBits = [4]uint16{512, 8, 32, 128}

const (
	irDecay     = 23000
	irNoise     = 2048
	irWarmup    = 32000
	irDecayMax  = irDecay + irNoise + irDecay
	irWarmupMax = irWarmup + irNoise
)

func (gb *GB) irNoise() int32 {
	noise := uint16(((9 + int32(gb.divCounter)) * 127) ^ (gb.displayCycles * 137))
	noise >>= 3
	noise %= irNoise
	return int32(noise)
}

func (gb *GB) irRun(cycles uint32) {
	if gb.model > ModelCGBE || !gb.cgbMode {
		return
	}
	isSensing := gb.io[ioRP]&0xC0 == 0xC0
	input := gb.infraredInput || gb.cartIr || gb.io[ioRP]&1 != 0
	if isSensing {
		gb.irWarmup = int32(uint32(gb.irWarmup) + cycles)
		if gb.irWarmup > irWarmupMax {
			gb.irWarmup = irWarmupMax
		}
	} else {
		gb.irWarmup = int32(uint32(gb.irWarmup) - cycles)
		if gb.irWarmup < 0 {
			gb.irWarmup = 0
		}
		input = false
	}

	if gb.irWarmup < irWarmup {
		input = false
	} else if gb.irWarmup != irWarmupMax {
		input = input && gb.irNoise() < gb.irWarmup-irWarmup
	}

	if input {
		gb.irDecay = int32(uint32(gb.irDecay) + cycles)
		if gb.irDecay > irDecayMax {
			gb.irDecay = irDecayMax
		}
	} else {
		gb.irDecay = int32(uint32(gb.irDecay) - cycles)
		if gb.irDecay < 0 {
			gb.irDecay = 0
		}
	}

	if gb.irDecay >= irDecay && gb.irDecay < irDecay+irNoise {
		input = input && gb.irNoise() > gb.irDecay-irDecay
	} else if gb.irDecay >= irDecay+irNoise {
		input = false
	}
	gb.effectiveIrInput = input
}

func (gb *GB) advanceTimaStateMachine() {
	if gb.timaReloadState == timaReloaded {
		gb.timaReloadState = timaRunning
	} else if gb.timaReloadState == timaReloading {
		gb.io[ioIF] |= 4
		gb.timaReloadState = timaReloaded
	}
}

func (gb *GB) increaseTima() {
	gb.io[ioTIMA]++
	if gb.io[ioTIMA] == 0 {
		gb.io[ioTIMA] = gb.io[ioTMA]
		gb.timaReloadState = timaReloading
	}
}

// serialMasterEdge is GB_serial_master_edge with no serial callbacks.
func (gb *GB) serialMasterEdge() {
	gb.serialMasterClock = !gb.serialMasterClock
	if !gb.serialMasterClock && gb.io[ioSC]&0x81 == 0x81 {
		gb.serialCount++
		if gb.serialCount == 8 {
			gb.serialCount = 0
			gb.io[ioSC] &^= 0x80
			gb.io[ioIF] |= 8
		}
		gb.io[ioSB] <<= 1
		gb.io[ioSB] |= 1
	}
}

// setInternalDivCounter is GB_set_internal_div_counter.
func (gb *GB) setInternalDivCounter(value uint16) {
	triggers := gb.divCounter &^ value
	if gb.io[ioTAC]&4 != 0 && triggers&tacTriggerBits[gb.io[ioTAC]&3] != 0 {
		gb.increaseTima()
	}
	if triggers&uint16(gb.serialMask) != 0 {
		gb.serialMasterEdge()
	}
	apuBit := uint16(0x1000)
	if gb.cgbDoubleSpeed {
		apuBit = 0x2000
	}
	if triggers&apuBit != 0 {
		gb.apuDivEvent()
	} else {
		secondary := ^gb.divCounter & value
		if secondary&apuBit != 0 {
			gb.apuDivSecondaryEvent()
		}
	}
	gb.divCounter = value
}

func notDouble(gb *GB) uint32 {
	if gb.cgbDoubleSpeed {
		return 0
	}
	return 1
}

func (gb *GB) timersRun(cycles uint8) {
	if gb.stopped {
		if gb.isCGB {
			gb.apu.apuCycles += uint16(1) << notDouble(gb)
		}
		gb.apuOutput.sampleCycles += (gb.apuOutput.sampleRate << notDouble(gb)) << 1
		return
	}

	gb.divCycles += int32(cycles)
	if gb.divCycles <= 0 {
		return
	}
	resume := gb.divState
	if resume != 1 && resume != 2 {
		gb.divCycles -= 3
		if gb.divCycles <= 0 {
			gb.divState = 1
			return
		}
	}
	for {
		if resume != 2 {
			gb.advanceTimaStateMachine()
			gb.setInternalDivCounter(gb.divCounter + 4)
			gb.apu.apuCycles += uint16(1) << notDouble(gb)
			gb.apuOutput.sampleCycles += (gb.apuOutput.sampleRate << notDouble(gb)) << 1
			gb.divCycles -= 4
			if gb.divCycles <= 0 {
				gb.divState = 2
				return
			}
		}
		resume = 0
		if gb.apu.pendingEnvelopeTick {
			gb.apuDelayedEnvelopeTick()
		}
	}
}

// advanceCycles is GB_advance_cycles.
func (gb *GB) advanceCycles(cycles uint8) {
	if gb.speedSwitchCountdown != 0 {
		if gb.speedSwitchCountdown == cycles {
			gb.cgbDoubleSpeed = !gb.cgbDoubleSpeed
			gb.speedSwitchCountdown = 0
		} else if gb.speedSwitchCountdown > cycles {
			gb.speedSwitchCountdown -= cycles
		} else {
			oldCycles := gb.speedSwitchCountdown
			cycles -= oldCycles
			gb.speedSwitchCountdown = 0
			gb.advanceCycles(oldCycles)
			gb.cgbDoubleSpeed = !gb.cgbDoubleSpeed
		}
	}
	gb.apu.pcmMask[0] = 0xFF
	gb.apu.pcmMask[1] = 0xFF
	gb.dmaCycles = uint16(cycles)

	gb.timersRun(cycles)

	if gb.speedSwitchHaltCountdown != 0 {
		gb.speedSwitchHaltCountdown -= int32(cycles)
		if gb.speedSwitchHaltCountdown <= 0 {
			gb.speedSwitchHaltCountdown = 0
			gb.halted = false
		}
	}

	if gb.speedSwitchFreeze != 0 {
		if gb.speedSwitchFreeze >= cycles {
			gb.speedSwitchFreeze -= cycles
			return
		}
		cycles -= gb.speedSwitchFreeze
		gb.speedSwitchFreeze = 0
	}

	if !gb.cgbDoubleSpeed {
		cycles <<= 1
	}

	if gb.io[ioLCDC]&lcdcEnable != 0 {
		gb.doubleSpeedAlignment += cycles
	}
	gb.cyclesSinceLastSync += uint64(cycles)
	gb.cyclesSinceRun += uint32(cycles)

	if gb.dataBusDecayCountdown != 0 {
		if gb.dataBusDecayCountdown <= uint32(cycles) {
			gb.dataBusDecayCountdown = 0
			gb.dataBus = 0xFF
		} else {
			gb.dataBusDecayCountdown -= uint32(cycles)
		}
	}

	gb.joypadRun(cycles)
	gb.apuRun(false)
	gb.displayRun(uint32(cycles), false)
	if !gb.stopped {
		gb.dmaRun()
	}
	gb.irRun(uint32(cycles))
}

// emulateTimerGlitch is GB_emulate_timer_glitch.
func (gb *GB) emulateTimerGlitch(oldTac, newTac uint8) {
	if oldTac&4 == 0 {
		return
	}
	oldClocks := tacTriggerBits[oldTac&3]
	newClocks := tacTriggerBits[newTac&3]
	if gb.divCounter&oldClocks != 0 {
		if newTac&4 == 0 || gb.divCounter&newClocks == 0 {
			gb.increaseTima()
		}
	}
}
