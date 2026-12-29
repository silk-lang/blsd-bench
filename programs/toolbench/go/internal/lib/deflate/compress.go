package deflate

// bitWriter packs bits LSB first.
type bitWriter struct {
	out  []byte
	acc  uint64
	nacc uint
}

func (w *bitWriter) bits(v uint64, n uint) {
	w.acc |= v << w.nacc
	w.nacc += n
	for w.nacc >= 8 {
		w.out = append(w.out, byte(w.acc))
		w.acc >>= 8
		w.nacc -= 8
	}
}

// huff writes a Huffman code of n bits, most significant bit first.
func (w *bitWriter) huff(code uint64, n uint) {
	var rev uint64
	for k := uint(0); k < n; k++ {
		rev |= (code >> k & 1) << (n - 1 - k)
	}
	w.bits(rev, n)
}

func (w *bitWriter) flush() []byte {
	if w.nacc > 0 {
		w.out = append(w.out, byte(w.acc))
		w.acc, w.nacc = 0, 0
	}
	return w.out
}

// literal writes symbol 0..287 with the fixed literal/length code.
func (w *bitWriter) literal(sym int) {
	switch {
	case sym < 144:
		w.huff(uint64(0x30+sym), 8)
	case sym < 256:
		w.huff(uint64(0x190+sym-144), 9)
	case sym < 280:
		w.huff(uint64(sym-256), 7)
	default:
		w.huff(uint64(0xC0+sym-280), 8)
	}
}

func (w *bitWriter) match(length, dist int) {
	k := 0
	for k+1 < len(lengthBase) && lengthBase[k+1] <= length {
		k++
	}
	w.literal(257 + k)
	w.bits(uint64(length-lengthBase[k]), lengthExtra[k])
	d := 0
	for d+1 < len(distBase) && distBase[d+1] <= dist {
		d++
	}
	w.huff(uint64(d), 5)
	w.bits(uint64(dist-distBase[d]), distExtra[d])
}

const (
	window     = 32768
	maxChain   = 128
	maxMatch   = 258
	minMatch   = 3
	noPosition = -1
)

// Compress returns one final fixed-Huffman deflate block holding the LZ77
// parse of spec/full.md (gzip).
func Compress(data []byte) []byte {
	n := len(data)
	w := &bitWriter{}
	w.bits(1, 1)             // BFINAL
	w.bits(1, 2)             // BTYPE 01: fixed Huffman
	head := map[uint32]int{} // three-byte key -> most recent candidate
	prev := make([]int, n)   // previous candidate with the same key
	key := func(p int) uint32 { return uint32(data[p])<<16 | uint32(data[p+1])<<8 | uint32(data[p+2]) }
	insert := func(p int) {
		if p+minMatch > n {
			return
		}
		k := key(p)
		if j, ok := head[k]; ok {
			prev[p] = j
		} else {
			prev[p] = noPosition
		}
		head[k] = p
	}
	for i := 0; i < n; {
		bestLen, bestPos := 0, 0
		if i+minMatch <= n {
			limit := min(maxMatch, n-i)
			j, ok := head[key(i)]
			for tries := 0; ok && j != noPosition && i-j <= window && tries < maxChain; tries++ {
				l := 0
				for l < limit && data[j+l] == data[i+l] {
					l++
				}
				if l > bestLen {
					bestLen, bestPos = l, j
				}
				j = prev[j]
			}
		}
		if bestLen >= minMatch {
			w.match(bestLen, i-bestPos)
			for p := i; p < i+bestLen; p++ {
				insert(p)
			}
			i += bestLen
			continue
		}
		w.literal(int(data[i]))
		insert(i)
		i++
	}
	w.literal(256)
	return w.flush()
}
