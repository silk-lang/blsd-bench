package gb

const (
	keyRight = iota
	keyLeft
	keyUp
	keyDown
	keyA
	keyB
	keySelect
	keyStart
)

const modelGBPBit = 0x20

func (gb *GB) shouldBounce() bool {
	return !gb.noBouncingEmulation && gb.model&modelGBPBit == 0
}

func (gb *GB) bounceForKey(key int) uint16 {
	if gb.model > ModelCGBE {
		return 0xBFF
	}
	if key == keyStart || key == keySelect {
		return 0x1FFF
	}
	return 0xFFF
}

func (gb *GB) getInput(key int) bool {
	ret := gb.keys[key]
	if gb.keyBounceTiming[key] == 0 {
		return ret
	}
	if gb.keyBounceTiming[key]&0x3FF > 0x300 {
		return ret
	}
	semiRandom := uint16((((int32(key) << 5) + int32(gb.divCounter)) * 17) ^ (gb.displayCycles * 13))
	semiRandom >>= 3
	if semiRandom < gb.keyBounceTiming[key] {
		ret = !ret
	}
	return ret
}

// updateJoyp is GB_update_joyp (single player, no SGB).
func (gb *GB) updateJoyp() {
	if gb.model&modelNoSFCBit != 0 {
		return
	}
	previousState := gb.io[ioJOYP] & 0xF
	keySelection := (gb.io[ioJOYP] >> 4) & 3
	gb.io[ioJOYP] &= 0xF0
	switch keySelection {
	case 3:
		gb.io[ioJOYP] |= 0x0F
	case 2:
		for i := 0; i < 4; i++ {
			gb.io[ioJOYP] |= b2u8(!gb.getInput(i)) << i
		}
		if !gb.illegalInputsAllowed {
			if gb.io[ioJOYP]&1 == 0 {
				gb.io[ioJOYP] |= 2
			}
			if gb.io[ioJOYP]&4 == 0 {
				gb.io[ioJOYP] |= 8
			}
		}
	case 1:
		for i := 0; i < 4; i++ {
			gb.io[ioJOYP] |= b2u8(!gb.getInput(i+4)) << i
		}
	case 0:
		for i := 0; i < 4; i++ {
			gb.io[ioJOYP] |= b2u8(!(gb.getInput(i) || gb.getInput(i+4))) << i
		}
	}
	if previousState&^(gb.io[ioJOYP]&0xF) != 0 {
		if gb.io[ioIF]&0x10 == 0 {
			gb.joypAccessed = true
			gb.io[ioIF] |= 0x10
		}
	}
	gb.io[ioJOYP] |= 0xC0
}

// SetKeyMask is GB_set_key_mask.
func (gb *GB) SetKeyMask(mask uint32) {
	for i := 0; i < keyMax; i++ {
		pressed := mask&(1<<i) != 0
		if gb.shouldBounce() && pressed != gb.keys[i] {
			gb.joypadIsStable = false
			gb.keyBounceTiming[i] = gb.bounceForKey(i)
		}
		gb.keys[i] = pressed
	}
	gb.inputsChanged = true
}

// joypadRun is GB_joypad_run.
func (gb *GB) joypadRun(cycles uint8) {
	if gb.joypadIsStable {
		if gb.inputsChanged {
			gb.updateJoyp()
			gb.inputsChanged = false
		}
		return
	}
	shouldUpdateJoyp := false
	gb.joypadIsStable = true
	if gb.joypSwitchingDelay != 0 {
		gb.joypadIsStable = false
		if gb.joypSwitchingDelay > cycles {
			gb.joypSwitchingDelay -= cycles
		} else {
			gb.joypSwitchingDelay = 0
			gb.io[ioJOYP] = (gb.joypSwitchValue & 0xF0) | (gb.io[ioJOYP] & 0x0F)
			shouldUpdateJoyp = true
		}
	}
	for i := 0; i < keyMax; i++ {
		if gb.keyBounceTiming[i] != 0 {
			gb.joypadIsStable = false
			shouldUpdateJoyp = true
			if gb.keyBounceTiming[i] > uint16(cycles) {
				gb.keyBounceTiming[i] -= uint16(cycles)
			} else {
				gb.keyBounceTiming[i] = 0
			}
		}
	}
	if gb.inputsChanged || shouldUpdateJoyp {
		gb.updateJoyp()
		gb.inputsChanged = false
	}
}

// updateFauxAnalog is GB_update_faux_analog with faux analog inputs unused.
func (gb *GB) updateFauxAnalog() {
	gb.fauxAnalogTicks++
}
