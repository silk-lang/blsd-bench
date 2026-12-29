package digest

// BLAKE2b-512 without a key (RFC 7693).

var blake2bSigma = [12][16]byte{
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
	{14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3},
	{11, 8, 12, 0, 5, 2, 15, 13, 10, 14, 3, 6, 7, 1, 9, 4},
	{7, 9, 3, 1, 13, 12, 11, 14, 2, 6, 5, 10, 4, 0, 15, 8},
	{9, 0, 5, 7, 2, 4, 10, 15, 14, 1, 11, 12, 6, 8, 3, 13},
	{2, 12, 6, 10, 0, 11, 8, 3, 4, 13, 7, 5, 15, 14, 1, 9},
	{12, 5, 1, 15, 14, 13, 4, 10, 0, 7, 6, 3, 9, 2, 8, 11},
	{13, 11, 7, 14, 12, 1, 3, 9, 5, 0, 15, 4, 8, 6, 2, 10},
	{6, 15, 14, 9, 11, 3, 0, 8, 12, 2, 13, 7, 1, 4, 10, 5},
	{10, 2, 8, 4, 7, 6, 1, 5, 15, 11, 9, 14, 3, 12, 13, 0},
	{0, 1, 2, 3, 4, 5, 6, 7, 8, 9, 10, 11, 12, 13, 14, 15},
	{14, 10, 4, 8, 9, 15, 13, 6, 1, 12, 0, 2, 11, 7, 5, 3}}

type blake2b struct {
	h     [8]uint64
	t     uint64 // bytes compressed so far (inputs stay below 2^64)
	block [128]byte
	n     int
}

// NewBLAKE2b returns a BLAKE2b hash with a 64-byte digest.
func NewBLAKE2b() Hash {
	b := &blake2b{h: sha512IV}
	b.h[0] ^= 0x01010000 ^ 64 // digest length 64, no key, fanout and depth 1
	return b
}

func (b *blake2b) compress(last bool) {
	var m [16]uint64
	for i := range m {
		m[i] = le64(b.block[8*i:])
	}
	var v [16]uint64
	copy(v[:8], b.h[:])
	copy(v[8:], sha512IV[:])
	v[12] ^= b.t
	if last {
		v[14] = ^v[14]
	}
	g := func(a, bb, c, d int, x, y uint64) {
		v[a] += v[bb] + x
		v[d] = rotr64(v[d]^v[a], 32)
		v[c] += v[d]
		v[bb] = rotr64(v[bb]^v[c], 24)
		v[a] += v[bb] + y
		v[d] = rotr64(v[d]^v[a], 16)
		v[c] += v[d]
		v[bb] = rotr64(v[bb]^v[c], 63)
	}
	for r := 0; r < 12; r++ {
		s := &blake2bSigma[r]
		g(0, 4, 8, 12, m[s[0]], m[s[1]])
		g(1, 5, 9, 13, m[s[2]], m[s[3]])
		g(2, 6, 10, 14, m[s[4]], m[s[5]])
		g(3, 7, 11, 15, m[s[6]], m[s[7]])
		g(0, 5, 10, 15, m[s[8]], m[s[9]])
		g(1, 6, 11, 12, m[s[10]], m[s[11]])
		g(2, 7, 8, 13, m[s[12]], m[s[13]])
		g(3, 4, 9, 14, m[s[14]], m[s[15]])
	}
	for i := range b.h {
		b.h[i] ^= v[i] ^ v[i+8]
	}
}

func (b *blake2b) Write(p []byte) {
	for len(p) > 0 {
		// A full block is compressed only once more input follows, since
		// the last block is compressed with the final flag.
		if b.n == len(b.block) {
			b.t += uint64(b.n)
			b.compress(false)
			b.n = 0
		}
		k := copy(b.block[b.n:], p)
		b.n += k
		p = p[k:]
	}
}

func (b *blake2b) Size() int { return 64 }

func (b *blake2b) Sum() []byte {
	b.t += uint64(b.n)
	for i := b.n; i < len(b.block); i++ {
		b.block[i] = 0
	}
	b.compress(true)
	var out []byte
	for _, v := range b.h {
		out = appendLE64(out, v)
	}
	return out
}
