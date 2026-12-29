// Package digest implements checksums and hash functions.
package digest

// POSIX cksum CRC: polynomial 0x04C11DB7, MSB first, no reflection.
var crcTable = func() (t [256]uint32) {
	for i := range t {
		c := uint32(i) << 24
		for k := 0; k < 8; k++ {
			if c&0x80000000 != 0 {
				c = c<<1 ^ 0x04C11DB7
			} else {
				c <<= 1
			}
		}
		t[i] = c
	}
	return t
}()

// Cksum accumulates the POSIX cksum CRC of a byte stream.
type Cksum struct {
	crc uint32
	n   uint64
}

func (c *Cksum) update(p []byte) {
	crc := c.crc
	for _, b := range p {
		crc = crc<<8 ^ crcTable[byte(crc>>24)^b]
	}
	c.crc = crc
}

// Write adds p to the checksum.
func (c *Cksum) Write(p []byte) {
	c.update(p)
	c.n += uint64(len(p))
}

// Size returns the number of bytes written.
func (c *Cksum) Size() uint64 { return c.n }

// Sum returns the CRC: the length is appended least significant byte first
// and the result is complemented. The Cksum itself is not changed.
func (c *Cksum) Sum() uint32 {
	t := *c
	for n := c.n; n != 0; n >>= 8 {
		t.update([]byte{byte(n)})
	}
	return ^t.crc
}
