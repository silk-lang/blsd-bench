package deflate

import "errors"

// ErrData reports a malformed deflate or gzip stream.
var ErrData = errors.New("invalid compressed data")

type bitReader struct {
	data []byte
	pos  int  // next byte
	bit  uint // bits of data[pos] already used
}

func (r *bitReader) bits(n uint) (int, error) {
	v := 0
	for k := uint(0); k < n; k++ {
		if r.pos >= len(r.data) {
			return 0, ErrData
		}
		v |= int(r.data[r.pos]>>r.bit&1) << k
		if r.bit++; r.bit == 8 {
			r.bit, r.pos = 0, r.pos+1
		}
	}
	return v, nil
}

func (r *bitReader) alignByte() {
	if r.bit > 0 {
		r.bit, r.pos = 0, r.pos+1
	}
}

// huffman is a canonical code: count[l] codes of length l, symbols sorted
// by code.
type huffman struct {
	count  [16]int
	symbol []int
}

// newHuffman builds the code for lengths. As zlib does, it rejects an
// over-subscribed code, and an incomplete one unless it is a literal or
// distance code made of a single one-bit code (or of no codes at all).
func newHuffman(lengths []int, lengthCodes bool) (*huffman, error) {
	h := &huffman{symbol: make([]int, 0, len(lengths))}
	maxLen := 0
	for _, l := range lengths {
		h.count[l]++
		maxLen = max(maxLen, l)
	}
	h.count[0] = 0
	left := 1
	for l := 1; l < 16; l++ {
		left = left<<1 - h.count[l]
		if left < 0 {
			return nil, ErrData // over-subscribed
		}
	}
	if maxLen > 0 && left > 0 && (lengthCodes || maxLen != 1) {
		return nil, ErrData // incomplete
	}
	for l := 1; l < 16; l++ {
		for s, sl := range lengths {
			if sl == l {
				h.symbol = append(h.symbol, s)
			}
		}
	}
	return h, nil
}

func (r *bitReader) decode(h *huffman) (int, error) {
	code, first, index := 0, 0, 0
	for l := 1; l < 16; l++ {
		b, err := r.bits(1)
		if err != nil {
			return 0, err
		}
		code |= b
		count := h.count[l]
		if code-first < count {
			return h.symbol[index+code-first], nil
		}
		index += count
		first = (first + count) << 1
		code <<= 1
	}
	return 0, ErrData
}

var codeLengthOrder = [19]int{16, 17, 18, 0, 8, 7, 9, 6, 10, 5, 11, 4, 12, 3, 13, 2, 14, 1, 15}

// Inflate decodes one deflate stream at the start of data and returns the
// output and the number of input bytes it used.
func Inflate(data []byte) ([]byte, int, error) {
	r := &bitReader{data: data}
	var out []byte
	fixedLit, _ := newHuffman(fixedLitLengths(), false)
	fixedDist, _ := newHuffman([]int{5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5,
		5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5, 5}, false)
	for {
		final, err := r.bits(1)
		if err != nil {
			return nil, 0, err
		}
		typ, err := r.bits(2)
		if err != nil {
			return nil, 0, err
		}
		switch typ {
		case 0:
			r.alignByte()
			if r.pos+4 > len(data) {
				return nil, 0, ErrData
			}
			n := int(data[r.pos]) | int(data[r.pos+1])<<8
			nn := int(data[r.pos+2]) | int(data[r.pos+3])<<8
			r.pos += 4
			if n != ^nn&0xffff || r.pos+n > len(data) {
				return nil, 0, ErrData
			}
			out = append(out, data[r.pos:r.pos+n]...)
			r.pos += n
		case 1:
			if out, err = r.codes(out, fixedLit, fixedDist); err != nil {
				return nil, 0, err
			}
		case 2:
			lit, dist, err := r.dynamic()
			if err != nil {
				return nil, 0, err
			}
			if out, err = r.codes(out, lit, dist); err != nil {
				return nil, 0, err
			}
		default:
			return nil, 0, ErrData
		}
		if final == 1 {
			r.alignByte()
			return out, r.pos, nil
		}
	}
}

func (r *bitReader) dynamic() (*huffman, *huffman, error) {
	hlit, err := r.bits(5)
	if err != nil {
		return nil, nil, err
	}
	hdist, err := r.bits(5)
	if err != nil {
		return nil, nil, err
	}
	hclen, err := r.bits(4)
	if err != nil {
		return nil, nil, err
	}
	nlit, ndist := hlit+257, hdist+1
	if nlit > 286 || ndist > 30 {
		return nil, nil, ErrData
	}
	var clens [19]int
	for k := 0; k < hclen+4; k++ {
		if clens[codeLengthOrder[k]], err = r.bits(3); err != nil {
			return nil, nil, err
		}
	}
	ch, err := newHuffman(clens[:], true)
	if err != nil {
		return nil, nil, err
	}
	lengths := make([]int, 0, nlit+ndist)
	for len(lengths) < nlit+ndist {
		sym, err := r.decode(ch)
		if err != nil {
			return nil, nil, err
		}
		if sym < 16 {
			lengths = append(lengths, sym)
			continue
		}
		prev, rep := 0, 0
		switch sym {
		case 16:
			if len(lengths) == 0 {
				return nil, nil, ErrData
			}
			prev = lengths[len(lengths)-1]
			rep, err = r.bits(2)
			rep += 3
		case 17:
			rep, err = r.bits(3)
			rep += 3
		default:
			rep, err = r.bits(7)
			rep += 11
		}
		if err != nil {
			return nil, nil, err
		}
		if len(lengths)+rep > nlit+ndist {
			return nil, nil, ErrData
		}
		for ; rep > 0; rep-- {
			lengths = append(lengths, prev)
		}
	}
	if lengths[256] == 0 {
		return nil, nil, ErrData // no end-of-block code
	}
	lit, err := newHuffman(lengths[:nlit], false)
	if err != nil {
		return nil, nil, err
	}
	dist, err := newHuffman(lengths[nlit:], false)
	if err != nil {
		return nil, nil, err
	}
	return lit, dist, nil
}

func (r *bitReader) codes(out []byte, lit, dist *huffman) ([]byte, error) {
	for {
		sym, err := r.decode(lit)
		if err != nil {
			return nil, err
		}
		switch {
		case sym < 256:
			out = append(out, byte(sym))
			continue
		case sym == 256:
			return out, nil
		case sym > 285:
			return nil, ErrData
		}
		sym -= 257
		extra, err := r.bits(lengthExtra[sym])
		if err != nil {
			return nil, err
		}
		length := lengthBase[sym] + extra
		dsym, err := r.decode(dist)
		if err != nil {
			return nil, err
		}
		if dsym >= 30 {
			return nil, ErrData
		}
		dextra, err := r.bits(distExtra[dsym])
		if err != nil {
			return nil, err
		}
		d := distBase[dsym] + dextra
		if d > len(out) {
			return nil, ErrData
		}
		start := len(out) - d
		for k := 0; k < length; k++ {
			out = append(out, out[start+k])
		}
	}
}
