package digest

// CRC-32 as in zlib: reflected polynomial 0xEDB88320, initial and final
// XOR 0xFFFFFFFF.

var crc32Table = func() (t [256]uint32) {
	for i := range t {
		c := uint32(i)
		for k := 0; k < 8; k++ {
			if c&1 != 0 {
				c = c>>1 ^ 0xEDB88320
			} else {
				c >>= 1
			}
		}
		t[i] = c
	}
	return t
}()

// UpdateCRC32 continues a CRC-32 (start with 0) over p.
func UpdateCRC32(crc uint32, p []byte) uint32 {
	crc = ^crc
	for _, b := range p {
		crc = crc32Table[byte(crc)^b] ^ crc>>8
	}
	return ^crc
}

// BSDSum continues the BSD checksum (sum -r) over p.
func BSDSum(c uint16, p []byte) uint16 {
	for _, b := range p {
		c = (c >> 1) + (c&1)<<15
		c += uint16(b)
	}
	return c
}

// SysVSum accumulates the byte sum of sum -s (modulo 2^32).
func SysVSum(s uint32, p []byte) uint32 {
	for _, b := range p {
		s += uint32(b)
	}
	return s
}

// SysVFinish folds a SysV byte sum into the 16-bit checksum.
func SysVFinish(s uint32) uint32 {
	r := s&0xffff + s>>16
	return r&0xffff + r>>16
}
