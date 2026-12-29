// Package codec encodes and decodes base64 and base32 (RFC 4648 standard
// alphabets) and hexadecimal.
package codec

const base64Alphabet = "ABCDEFGHIJKLMNOPQRSTUVWXYZabcdefghijklmnopqrstuvwxyz0123456789+/"

// invalid marks bytes outside an alphabet in a decode table.
const invalid = 0xFF

var base64Values = decodeTable(base64Alphabet)

func decodeTable(alphabet string) (t [256]byte) {
	for i := range t {
		t[i] = invalid
	}
	for i := 0; i < len(alphabet); i++ {
		t[alphabet[i]] = byte(i)
	}
	return t
}

// Base64Encode appends the padded base64 encoding of src to dst.
func Base64Encode(dst, src []byte) []byte {
	for len(src) >= 3 {
		v := uint(src[0])<<16 | uint(src[1])<<8 | uint(src[2])
		dst = append(dst, base64Alphabet[v>>18], base64Alphabet[v>>12&63],
			base64Alphabet[v>>6&63], base64Alphabet[v&63])
		src = src[3:]
	}
	switch len(src) {
	case 1:
		v := uint(src[0]) << 16
		dst = append(dst, base64Alphabet[v>>18], base64Alphabet[v>>12&63], '=', '=')
	case 2:
		v := uint(src[0])<<16 | uint(src[1])<<8
		dst = append(dst, base64Alphabet[v>>18], base64Alphabet[v>>12&63], base64Alphabet[v>>6&63], '=')
	}
	return dst
}

// Base64Decode appends the bytes encoded by src to dst. src must be whole
// groups of 4 alphabet characters, with '=' only as the last one or two
// characters; trailing bits are not checked. ok is false otherwise.
func Base64Decode(dst, src []byte) (out []byte, ok bool) {
	if len(src)%4 != 0 {
		return dst, false
	}
	for len(src) > 0 {
		g := src[:4]
		src = src[4:]
		pad := 0
		if len(src) == 0 {
			switch {
			case g[2] == '=' && g[3] == '=':
				pad = 2
			case g[3] == '=':
				pad = 1
			}
		}
		var v uint
		for i := 0; i < 4-pad; i++ {
			x := base64Values[g[i]]
			if x == invalid {
				return dst, false
			}
			v |= uint(x) << (18 - 6*i)
		}
		dst = append(dst, byte(v>>16), byte(v>>8), byte(v))[:len(dst)+3-pad]
	}
	return dst, true
}
