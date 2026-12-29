package gb

// LD r,r' handlers (the LD_X_Y, LD_X_DHL and LD_DHL_Y macros of sm83_cpu.c).

func ldBC(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regBC]))<<8
}
func ldBD(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regDE]>>8))<<8
}
func ldBE(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regDE]))<<8
}
func ldBH(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regHL]>>8))<<8
}
func ldBL(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regHL]))<<8
}
func ldBA(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(uint8(gb.regs[regAF]>>8))<<8
}
func ldBDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regBC] = gb.regs[regBC]&0x00FF | uint16(v)<<8
}
func ldCB(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regBC]>>8))
}
func ldCD(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regDE]>>8))
}
func ldCE(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regDE]))
}
func ldCH(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regHL]>>8))
}
func ldCL(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regHL]))
}
func ldCA(gb *GB, opcode uint8) {
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(uint8(gb.regs[regAF]>>8))
}
func ldCDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regBC] = gb.regs[regBC]&0xFF00 | uint16(v)
}
func ldDB(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regBC]>>8))<<8
}
func ldDC(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regBC]))<<8
}
func ldDE(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regDE]))<<8
}
func ldDH(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regHL]>>8))<<8
}
func ldDL(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regHL]))<<8
}
func ldDA(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(uint8(gb.regs[regAF]>>8))<<8
}
func ldDDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regDE] = gb.regs[regDE]&0x00FF | uint16(v)<<8
}
func ldEB(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regBC]>>8))
}
func ldEC(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regBC]))
}
func ldED(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regDE]>>8))
}
func ldEH(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regHL]>>8))
}
func ldEL(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regHL]))
}
func ldEA(gb *GB, opcode uint8) {
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(uint8(gb.regs[regAF]>>8))
}
func ldEDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regDE] = gb.regs[regDE]&0xFF00 | uint16(v)
}
func ldHB(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regBC]>>8))<<8
}
func ldHC(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regBC]))<<8
}
func ldHD(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regDE]>>8))<<8
}
func ldHE(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regDE]))<<8
}
func ldHL(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regHL]))<<8
}
func ldHA(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(uint8(gb.regs[regAF]>>8))<<8
}
func ldHDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regHL] = gb.regs[regHL]&0x00FF | uint16(v)<<8
}
func ldLB(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regBC]>>8))
}
func ldLC(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regBC]))
}
func ldLD(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regDE]>>8))
}
func ldLE(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regDE]))
}
func ldLH(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regHL]>>8))
}
func ldLA(gb *GB, opcode uint8) {
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(uint8(gb.regs[regAF]>>8))
}
func ldLDhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regHL] = gb.regs[regHL]&0xFF00 | uint16(v)
}
func ldAB(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regBC]>>8))<<8
}
func ldAC(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regBC]))<<8
}
func ldAD(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regDE]>>8))<<8
}
func ldAE(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regDE]))<<8
}
func ldAH(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regHL]>>8))<<8
}
func ldAL(gb *GB, opcode uint8) {
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(uint8(gb.regs[regHL]))<<8
}
func ldADhl(gb *GB, opcode uint8) {
	v := gb.cycleRead(gb.regs[regHL])
	gb.regs[regAF] = gb.regs[regAF]&0x00FF | uint16(v)<<8
}
func ldDhlB(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regBC]>>8)) }
func ldDhlC(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regBC])) }
func ldDhlD(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regDE]>>8)) }
func ldDhlE(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regDE])) }
func ldDhlH(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regHL]>>8)) }
func ldDhlL(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regHL])) }
func ldDhlA(gb *GB, opcode uint8) { gb.cycleWrite(gb.regs[regHL], uint8(gb.regs[regAF]>>8)) }
