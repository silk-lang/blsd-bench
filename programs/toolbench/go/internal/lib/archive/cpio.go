package archive

// CpioEntry returns a newc entry: fields are ino, mode, uid, gid, nlink,
// mtime, filesize, devmajor, devminor, rdevmajor, rdevminor.
func CpioEntry(fields [11]uint32, name string, body []byte) []byte {
	const digits = "0123456789ABCDEF"
	hex := func(dst []byte, v uint32) []byte {
		for k := 28; k >= 0; k -= 4 {
			dst = append(dst, digits[v>>uint(k)&15])
		}
		return dst
	}
	out := []byte("070701")
	for _, v := range fields {
		out = hex(out, v)
	}
	namesize := len(name) + 1
	out = hex(out, uint32(namesize))
	out = hex(out, 0)
	out = append(out, name...)
	out = append(out, 0)
	out = append(out, make([]byte, padLen(110+namesize, 4))...)
	out = append(out, body...)
	return append(out, make([]byte, padLen(len(body), 4))...)
}

// CpioTrailer returns the TRAILER!!! entry.
func CpioTrailer() []byte {
	return CpioEntry([11]uint32{0, 0, 0, 0, 1}, "TRAILER!!!", nil)
}

// CpioPad returns the zero bytes that pad n bytes to a multiple of 512.
func CpioPad(n int) []byte { return make([]byte, padLen(n, 512)) }

// CpioMember is one entry read from an archive.
type CpioMember struct {
	Name  string
	Mode  uint32
	Mtime int64
	Data  []byte
}

// CpioReader reads the entries of an archive held in memory.
type CpioReader struct {
	data []byte
	pos  int
}

// NewCpioReader starts reading data.
func NewCpioReader(data []byte) *CpioReader { return &CpioReader{data: data} }

func unhex(c byte) (uint32, bool) {
	switch {
	case c >= '0' && c <= '9':
		return uint32(c - '0'), true
	case c >= 'a' && c <= 'f':
		return uint32(c-'a') + 10, true
	case c >= 'A' && c <= 'F':
		return uint32(c-'A') + 10, true
	}
	return 0, false
}

// Next returns the next entry, nil after the trailer, or ErrData.
func (r *CpioReader) Next() (*CpioMember, error) {
	data, n := r.data, len(r.data)
	pos := r.pos
	if n-pos < 110 || string(data[pos:pos+6]) != "070701" {
		return nil, ErrData
	}
	var f [13]uint32
	for k := range f {
		for _, c := range data[pos+6+8*k : pos+14+8*k] {
			d, ok := unhex(c)
			if !ok {
				return nil, ErrData
			}
			f[k] = f[k]<<4 | d
		}
	}
	mode, mtime, filesize, namesize := f[1], f[5], int(f[6]), int(f[11])
	if namesize == 0 || pos+110+namesize > n {
		return nil, ErrData
	}
	name := string(data[pos+110 : pos+110+namesize-1])
	pos += 110 + namesize
	pos += padLen(pos, 4)
	if name == "TRAILER!!!" {
		r.pos = pos
		return nil, nil
	}
	if pos+filesize > n {
		return nil, ErrData
	}
	m := &CpioMember{Name: name, Mode: mode, Mtime: int64(mtime), Data: data[pos : pos+filesize]}
	pos += filesize
	r.pos = pos + padLen(pos, 4)
	return m, nil
}
