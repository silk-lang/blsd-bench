package archive

import (
	"strconv"
	"strings"
)

// Tar typeflags.
const (
	TarFile    = '0'
	TarDir     = '5'
	TarSymlink = '2'
)

// splitTarName returns the prefix and name fields for name.
func splitTarName(name string) (string, string, bool) {
	if len(name) <= 100 {
		return "", name, true
	}
	for i := 0; i < len(name); i++ {
		if name[i] == '/' && len(name)-i-1 <= 100 {
			if len(name)-i-1 >= 1 && i <= 155 {
				return name[:i], name[i+1:], true
			}
			return "", "", false
		}
	}
	return "", "", false
}

// octal formats v as Python's "%0<digits>o" followed by a NUL.
func octal(v int64, digits int) []byte {
	sign := ""
	if v < 0 {
		sign, v, digits = "-", -v, digits-1
	}
	s := strconv.FormatInt(v, 8)
	for len(s) < digits {
		s = "0" + s
	}
	return append([]byte(sign+s), 0)
}

// TarHeader returns the ustar header block of a member; false when the
// name or link does not fit.
func TarHeader(name string, mode uint32, size, mtime int64, typ byte, link string) ([]byte, bool) {
	prefix, short, ok := splitTarName(name)
	if !ok || len(link) > 100 {
		return nil, false
	}
	h := make([]byte, 512)
	put := func(off int, b []byte) { copy(h[off:], b) }
	put(0, []byte(short))
	put(100, octal(int64(mode), 7))
	put(108, octal(0, 7))
	put(116, octal(0, 7))
	put(124, octal(size, 11))
	put(136, octal(mtime, 11))
	put(148, []byte("        "))
	h[156] = typ
	put(157, []byte(link))
	put(257, []byte("ustar\x00"))
	put(263, []byte("00"))
	put(329, octal(0, 7))
	put(337, octal(0, 7))
	put(345, []byte(prefix))
	sum := int64(0)
	for _, b := range h {
		sum += int64(b)
	}
	put(148, append(octal(sum, 6), ' '))
	return h, true
}

// TarPad returns the zero bytes that pad n data bytes to a block.
func TarPad(n int) []byte { return make([]byte, padLen(n, 512)) }

// TarEnd returns the two zero blocks and the padding that end an archive
// of n bytes so far.
func TarEnd(n int) []byte {
	n += 1024
	return make([]byte, 1024+padLen(n, 10240))
}

// parseOctal reads a numeric header field; false when malformed.
func parseOctal(f []byte) (int64, bool) {
	i := 0
	for i < len(f) && f[i] == ' ' {
		i++
	}
	v := int64(0)
	for ; i < len(f) && f[i] != 0 && f[i] != ' '; i++ {
		c := f[i]
		if c < '0' || c > '7' {
			return 0, false
		}
		v = v*8 + int64(c-'0')
	}
	return v, true
}

func cstr(f []byte) string {
	for i, c := range f {
		if c == 0 {
			return string(f[:i])
		}
	}
	return string(f)
}

// TarMember is one member read from an archive.
type TarMember struct {
	Name  string
	Type  byte
	Mode  uint32
	Size  int64
	Mtime int64
	Link  string
	Data  []byte
}

// TarReader reads the members of an archive held in memory.
type TarReader struct {
	data []byte
	pos  int
}

// NewTarReader starts reading data.
func NewTarReader(data []byte) *TarReader { return &TarReader{data: data} }

// Next returns the next member, nil at the end, or ErrData.
func (r *TarReader) Next() (*TarMember, error) {
	data, n := r.data, len(r.data)
	if r.pos == n {
		return nil, nil
	}
	if n-r.pos < 512 {
		return nil, ErrData
	}
	h := data[r.pos : r.pos+512]
	zero := true
	for _, b := range h {
		if b != 0 {
			zero = false
			break
		}
	}
	if zero {
		return nil, nil
	}
	stored, ok := parseOctal(h[148:156])
	sum := int64(256)
	for k, b := range h {
		if k < 148 || k >= 156 {
			sum += int64(b)
		}
	}
	if !ok || stored != sum {
		return nil, ErrData
	}
	mode, ok1 := parseOctal(h[100:108])
	size, ok2 := parseOctal(h[124:136])
	mtime, ok3 := parseOctal(h[136:148])
	if !ok1 || !ok2 || !ok3 {
		return nil, ErrData
	}
	name := cstr(h[0:100])
	if string(h[257:263]) == "ustar\x00" {
		if prefix := cstr(h[345:500]); prefix != "" {
			name = prefix + "/" + name
		}
	}
	m := &TarMember{Name: name, Type: h[156], Mode: uint32(mode), Size: size, Mtime: mtime, Link: cstr(h[157:257])}
	r.pos += 512
	if size > int64(n-r.pos) {
		return nil, ErrData
	}
	end := r.pos + int(size) + padLen(int(size), 512)
	if end > n {
		return nil, ErrData
	}
	m.Data = data[r.pos : r.pos+int(size)]
	r.pos = end
	return m, nil
}

// TarKind maps a typeflag to an extraction kind (0 for skipped types).
func TarKind(typ byte) byte {
	switch typ {
	case '0', 0:
		return File
	case '5':
		return Dir
	case '2':
		return Link
	}
	return 0
}

// TrimSlash removes trailing slashes.
func TrimSlash(s string) string { return strings.TrimRight(s, "/") }
