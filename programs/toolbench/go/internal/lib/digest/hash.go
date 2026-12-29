package digest

// Hash is a streaming message digest.
type Hash interface {
	Write(p []byte)
	// Sum returns the digest of everything written; the Hash must not be
	// written to afterwards.
	Sum() []byte
	// Size is the digest length in bytes.
	Size() int
}

// md is the Merkle–Damgård framing shared by MD5 and the SHA family:
// full blocks go to compress, the tail is buffered.
type md struct {
	block    []byte
	n        int    // bytes buffered in block
	length   uint64 // total bytes written
	compress func(block []byte)
}

func (h *md) Write(p []byte) {
	h.length += uint64(len(p))
	if h.n > 0 {
		k := copy(h.block[h.n:], p)
		h.n += k
		p = p[k:]
		if h.n < len(h.block) {
			return
		}
		h.compress(h.block)
		h.n = 0
	}
	for len(p) >= len(h.block) {
		h.compress(p[:len(h.block)])
		p = p[len(h.block):]
	}
	h.n = copy(h.block, p)
}

// pad appends 0x80, zeros and the message length in bits (lenBytes bytes,
// big- or little-endian) so that the message fills whole blocks.
func (h *md) pad(lenBytes int, bigEndian bool) {
	bits := h.length * 8
	size := uint64(len(h.block))
	zeros := (size - (h.length+1+uint64(lenBytes))%size) % size
	tail := make([]byte, 1+zeros+uint64(lenBytes))
	tail[0] = 0x80
	l := tail[len(tail)-lenBytes:]
	for k := 0; k < 8; k++ {
		if bigEndian {
			l[lenBytes-1-k] = byte(bits >> (8 * k))
		} else {
			l[k] = byte(bits >> (8 * k))
		}
	}
	h.Write(tail)
}

func be32(b []byte) uint32 {
	return uint32(b[0])<<24 | uint32(b[1])<<16 | uint32(b[2])<<8 | uint32(b[3])
}

func le32(b []byte) uint32 {
	return uint32(b[0]) | uint32(b[1])<<8 | uint32(b[2])<<16 | uint32(b[3])<<24
}

func be64(b []byte) uint64 { return uint64(be32(b))<<32 | uint64(be32(b[4:])) }

func le64(b []byte) uint64 { return uint64(le32(b)) | uint64(le32(b[4:]))<<32 }

func appendBE32(dst []byte, v uint32) []byte {
	return append(dst, byte(v>>24), byte(v>>16), byte(v>>8), byte(v))
}

func appendLE32(dst []byte, v uint32) []byte {
	return append(dst, byte(v), byte(v>>8), byte(v>>16), byte(v>>24))
}

func appendBE64(dst []byte, v uint64) []byte {
	return appendBE32(appendBE32(dst, uint32(v>>32)), uint32(v))
}

func appendLE64(dst []byte, v uint64) []byte {
	return appendLE32(appendLE32(dst, uint32(v)), uint32(v>>32))
}

func rotl32(x uint32, k uint) uint32 { return x<<k | x>>(32-k) }

func rotr32(x uint32, k uint) uint32 { return x>>k | x<<(32-k) }

func rotr64(x uint64, k uint) uint64 { return x>>k | x<<(64-k) }
