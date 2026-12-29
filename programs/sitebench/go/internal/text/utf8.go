// Package text holds byte-level helpers: UTF-8 validation, line splitting,
// whitespace trimming, HTML escaping and slugs.
package text

import "unicode/utf8"

// InvalidUTF8 returns the offset of the first byte of the first invalid
// UTF-8 sequence in b, or -1 if b is valid. Overlong forms, surrogates and
// code points above U+10FFFF are invalid.
func InvalidUTF8(b []byte) int {
	i := 0
	for i < len(b) {
		c := b[i]
		if c < utf8.RuneSelf {
			i++
			continue
		}
		r, size := utf8.DecodeRune(b[i:])
		if r == utf8.RuneError && size == 1 {
			return i
		}
		i += size
	}
	return -1
}
