// Package numconv parses count arguments and formats decimal numbers.
package numconv

import "strconv"

// ParseCount accepts 1 to 18 ASCII digits (spec/m1.md 1.5).
func ParseCount(s string) (int64, bool) {
	if len(s) == 0 || len(s) > 18 {
		return 0, false
	}
	var v int64
	for i := 0; i < len(s); i++ {
		c := s[i]
		if c < '0' || c > '9' {
			return 0, false
		}
		v = v*10 + int64(c-'0')
	}
	return v, true
}

// AppendUint appends the decimal digits of v to dst.
func AppendUint(dst []byte, v uint64) []byte { return strconv.AppendUint(dst, v, 10) }

// AppendInt appends the decimal digits of v (with a leading '-' if negative).
func AppendInt(dst []byte, v int64) []byte { return strconv.AppendInt(dst, v, 10) }

// ParsePositive is ParseCount that also rejects 0.
func ParsePositive(s string) (int64, bool) {
	v, ok := ParseCount(s)
	return v, ok && v > 0
}

// ParseInt accepts an optional '-' and 1 to 18 ASCII digits (the integers
// of spec/standard.md 1).
func ParseInt(s string) (int64, bool) {
	if len(s) > 0 && s[0] == '-' {
		v, ok := ParseCount(s[1:])
		return -v, ok
	}
	return ParseCount(s)
}

// IsInt reports whether s is an integer as ParseInt accepts it.
func IsInt(s string) bool {
	_, ok := ParseInt(s)
	return ok
}

// AppendUintPad appends v in base (2 to 36, lowercase digits), padded on
// the left with pad to at least width bytes.
func AppendUintPad(dst []byte, v uint64, base, width int, pad byte) []byte {
	var tmp [64]byte
	digits := strconv.AppendUint(tmp[:0], v, base)
	for k := len(digits); k < width; k++ {
		dst = append(dst, pad)
	}
	return append(dst, digits...)
}

// AppendIntPad appends the decimal v (with '-' if negative), padded on the
// left with spaces to at least width bytes.
func AppendIntPad(dst []byte, v int64, width int) []byte {
	var tmp [24]byte
	digits := strconv.AppendInt(tmp[:0], v, 10)
	for k := len(digits); k < width; k++ {
		dst = append(dst, ' ')
	}
	return append(dst, digits...)
}

// ParseSize parses a count with an optional K, M or G suffix (powers of
// 1024); the value must be below 2^63.
func ParseSize(s string) (int64, bool) {
	mult := int64(1)
	if n := len(s); n > 0 {
		switch s[n-1] {
		case 'K':
			mult = 1 << 10
		case 'M':
			mult = 1 << 20
		case 'G':
			mult = 1 << 30
		}
		if mult > 1 {
			s = s[:n-1]
		}
	}
	v, ok := ParseCount(s)
	if !ok || v > (1<<63-1)/mult {
		return 0, false
	}
	return v * mult, true
}
