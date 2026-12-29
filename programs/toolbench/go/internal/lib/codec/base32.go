package codec

const base32Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZ234567"

var base32Values = decodeTable(base32Alphabet)

// base32Used maps the input bytes of a final group to its characters.
var base32Used = [6]int{0, 2, 4, 5, 7, 8}

// Base32Encode appends the padded base32 encoding of src to dst.
func Base32Encode(dst, src []byte) []byte {
	for len(src) > 0 {
		var group [5]byte
		n := copy(group[:], src)
		src = src[n:]
		var v uint64
		for _, b := range group {
			v = v<<8 | uint64(b)
		}
		used := base32Used[n]
		for k := 0; k < 8; k++ {
			if k < used {
				dst = append(dst, base32Alphabet[v>>(35-5*k)&31])
			} else {
				dst = append(dst, '=')
			}
		}
	}
	return dst
}

// Base32Decode appends the bytes encoded by src to dst. src must be whole
// groups of 8 characters; only the final group may end in padding, of
// 1, 3, 4 or 6 '='. Trailing bits are not checked.
func Base32Decode(dst, src []byte) (out []byte, ok bool) {
	if len(src)%8 != 0 {
		return dst, false
	}
	for len(src) > 0 {
		g := src[:8]
		src = src[8:]
		body := len(g)
		for body > 0 && g[body-1] == '=' {
			body--
		}
		switch pad := 8 - body; {
		case pad != 0 && len(src) > 0:
			return dst, false
		case pad == 2 || pad == 5 || pad > 6:
			return dst, false
		}
		var v uint64
		for _, c := range g[:body] {
			x := base32Values[c]
			if x == invalid {
				return dst, false
			}
			v = v<<5 | uint64(x)
		}
		nbits := 5 * body
		nbytes := nbits / 8
		v >>= nbits - 8*nbytes
		for k := nbytes - 1; k >= 0; k-- {
			dst = append(dst, byte(v>>(8*k)))
		}
	}
	return dst, true
}
