package codec

const hexDigits = "0123456789abcdef"

var hexValues = func() [256]byte {
	t := decodeTable(hexDigits)
	for c := byte('A'); c <= 'F'; c++ {
		t[c] = c - 'A' + 10
	}
	return t
}()

// HexEncode appends the lowercase hexadecimal encoding of src to dst.
func HexEncode(dst, src []byte) []byte {
	for _, b := range src {
		dst = append(dst, hexDigits[b>>4], hexDigits[b&15])
	}
	return dst
}

// HexDecode appends the bytes encoded by src (an even number of hex digits
// of either case) to dst; ok is false otherwise.
func HexDecode(dst, src []byte) (out []byte, ok bool) {
	if len(src)%2 != 0 {
		return dst, false
	}
	for i := 0; i < len(src); i += 2 {
		hi, lo := hexValues[src[i]], hexValues[src[i+1]]
		if hi == invalid || lo == invalid {
			return dst, false
		}
		dst = append(dst, hi<<4|lo)
	}
	return dst, true
}
