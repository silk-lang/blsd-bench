// Package iconv implements iconv -f FROM -t TO [FILE] (spec/full.md):
// UTF-8, ASCII, Latin-1, UTF-16LE/BE and UTF-32LE/BE.
package iconv

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type encoding int

const (
	utf8 encoding = iota
	ascii
	latin1
	utf16le
	utf16be
	utf32le
	utf32be
)

var names = map[string]encoding{
	"UTF-8": utf8, "UTF8": utf8, "ASCII": ascii, "US-ASCII": ascii,
	"LATIN1": latin1, "ISO-8859-1": latin1, "ISO8859-1": latin1,
	"UTF-16LE": utf16le, "UTF-16BE": utf16be, "UTF-32LE": utf32le, "UTF-32BE": utf32be,
}

// upper folds ASCII letters to upper case.
func upper(s string) string {
	b := []byte(s)
	for i, c := range b {
		if c >= 'a' && c <= 'z' {
			b[i] = c - 'a' + 'A'
		}
	}
	return string(b)
}

func isSurrogate(r uint32) bool { return r >= 0xD800 && r <= 0xDFFF }

func decodeUTF8(b []byte) ([]uint32, bool) {
	var out []uint32
	for i := 0; i < len(b); {
		c := uint32(b[i])
		var n int
		var r, lo uint32
		switch {
		case c < 0x80:
			out = append(out, c)
			i++
			continue
		case c&0xE0 == 0xC0:
			n, r, lo = 2, c&0x1F, 0x80
		case c&0xF0 == 0xE0:
			n, r, lo = 3, c&0x0F, 0x800
		case c&0xF8 == 0xF0:
			n, r, lo = 4, c&0x07, 0x10000
		default:
			return nil, false
		}
		if i+n > len(b) {
			return nil, false
		}
		for k := 1; k < n; k++ {
			if b[i+k]&0xC0 != 0x80 {
				return nil, false
			}
			r = r<<6 | uint32(b[i+k]&0x3F)
		}
		if r < lo || r > 0x10FFFF || isSurrogate(r) {
			return nil, false
		}
		out = append(out, r)
		i += n
	}
	return out, true
}

func unit16(b []byte, big bool) uint32 {
	if big {
		return uint32(b[0])<<8 | uint32(b[1])
	}
	return uint32(b[1])<<8 | uint32(b[0])
}

func decode(b []byte, e encoding) ([]uint32, bool) {
	var out []uint32
	switch e {
	case utf8:
		return decodeUTF8(b)
	case ascii, latin1:
		for _, c := range b {
			if e == ascii && c > 0x7F {
				return nil, false
			}
			out = append(out, uint32(c))
		}
	case utf16le, utf16be:
		if len(b)%2 != 0 {
			return nil, false
		}
		big := e == utf16be
		for i := 0; i < len(b); i += 2 {
			u := unit16(b[i:], big)
			switch {
			case u >= 0xDC00 && u <= 0xDFFF:
				return nil, false
			case u >= 0xD800 && u <= 0xDBFF:
				if i+4 > len(b) {
					return nil, false
				}
				v := unit16(b[i+2:], big)
				if v < 0xDC00 || v > 0xDFFF {
					return nil, false
				}
				out = append(out, 0x10000+(u-0xD800)<<10+(v-0xDC00))
				i += 2
			default:
				out = append(out, u)
			}
		}
	default:
		if len(b)%4 != 0 {
			return nil, false
		}
		for i := 0; i < len(b); i += 4 {
			var r uint32
			if e == utf32be {
				r = uint32(b[i])<<24 | uint32(b[i+1])<<16 | uint32(b[i+2])<<8 | uint32(b[i+3])
			} else {
				r = uint32(b[i+3])<<24 | uint32(b[i+2])<<16 | uint32(b[i+1])<<8 | uint32(b[i])
			}
			if r > 0x10FFFF || isSurrogate(r) {
				return nil, false
			}
			out = append(out, r)
		}
	}
	return out, true
}

func encode(rs []uint32, e encoding) ([]byte, bool) {
	var out []byte
	put16 := func(u uint32) {
		if e == utf16be {
			out = append(out, byte(u>>8), byte(u))
		} else {
			out = append(out, byte(u), byte(u>>8))
		}
	}
	for _, r := range rs {
		switch e {
		case utf8:
			switch {
			case r < 0x80:
				out = append(out, byte(r))
			case r < 0x800:
				out = append(out, 0xC0|byte(r>>6), 0x80|byte(r&0x3F))
			case r < 0x10000:
				out = append(out, 0xE0|byte(r>>12), 0x80|byte(r>>6&0x3F), 0x80|byte(r&0x3F))
			default:
				out = append(out, 0xF0|byte(r>>18), 0x80|byte(r>>12&0x3F), 0x80|byte(r>>6&0x3F), 0x80|byte(r&0x3F))
			}
		case ascii, latin1:
			if e == ascii && r > 0x7F || r > 0xFF {
				return nil, false
			}
			out = append(out, byte(r))
		case utf16le, utf16be:
			if r >= 0x10000 {
				v := r - 0x10000
				put16(0xD800 + v>>10)
				put16(0xDC00 + v&0x3FF)
			} else {
				put16(r)
			}
		case utf32be:
			out = append(out, byte(r>>24), byte(r>>16), byte(r>>8), byte(r))
		default:
			out = append(out, byte(r), byte(r>>8), byte(r>>16), byte(r>>24))
		}
	}
	return out, true
}

func Main(args []string) int {
	var fArg, tArg string
	var hasF, hasT bool
	p := opts.New(args, "f:t:")
	for p.Next() {
		if p.Letter == 'f' {
			fArg, hasF = p.Arg, true
		} else {
			tArg, hasT = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	if !hasF || !hasT {
		return diag.MissingOption()
	}
	from, ok := names[upper(fArg)]
	if !ok {
		return diag.InvalidArgument(fArg)
	}
	to, ok := names[upper(tArg)]
	if !ok {
		return diag.InvalidArgument(tArg)
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	rs, ok := decode(data, from)
	if !ok {
		return diag.DataError(op)
	}
	out, ok := encode(rs, to)
	if !ok {
		diag.Print(op + ": cannot convert")
		return 2
	}
	stream.Write(out)
	return 0
}
