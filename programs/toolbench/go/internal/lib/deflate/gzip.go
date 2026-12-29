package deflate

// CRC computes the CRC-32 of p (the caller supplies the digest library's).
type CRC func(p []byte) uint32

func appendLE32(dst []byte, v uint32) []byte {
	return append(dst, byte(v), byte(v>>8), byte(v>>16), byte(v>>24))
}

// Gzip returns a gzip member of data: the fixed header (no name, mtime 0,
// OS 255), the Compress block, the CRC-32 and the length mod 2^32.
func Gzip(data []byte, crc CRC) []byte {
	out := []byte{0x1f, 0x8b, 8, 0, 0, 0, 0, 0, 0, 0xff}
	out = append(out, Compress(data)...)
	out = appendLE32(out, crc(data))
	return appendLE32(out, uint32(len(data)))
}

// Gunzip decodes one or more concatenated gzip members (RFC 1952),
// verifying each CRC-32 and length. Anything else is ErrData.
func Gunzip(data []byte, crc CRC) ([]byte, error) {
	if len(data) == 0 {
		return nil, ErrData
	}
	var out []byte
	for len(data) > 0 {
		body, rest, err := member(data, crc)
		if err != nil {
			return nil, err
		}
		out = append(out, body...)
		data = rest
	}
	return out, nil
}

func le32(b []byte) uint32 {
	return uint32(b[0]) | uint32(b[1])<<8 | uint32(b[2])<<16 | uint32(b[3])<<24
}

func member(data []byte, crc CRC) (body, rest []byte, err error) {
	if len(data) < 10 || data[0] != 0x1f || data[1] != 0x8b || data[2] != 8 {
		return nil, nil, ErrData
	}
	flags := data[3]
	if flags&0xe0 != 0 {
		return nil, nil, ErrData
	}
	p := 10
	if flags&4 != 0 { // FEXTRA
		if p+2 > len(data) {
			return nil, nil, ErrData
		}
		p += 2 + (int(data[p]) | int(data[p+1])<<8)
	}
	for _, flag := range []byte{8, 16} { // FNAME, FCOMMENT: NUL-terminated
		if flags&flag == 0 {
			continue
		}
		for p < len(data) && data[p] != 0 {
			p++
		}
		p++
	}
	if flags&2 != 0 { // FHCRC, not verified (as the reference)
		p += 2
	}
	if p > len(data) {
		return nil, nil, ErrData
	}
	body, used, err := Inflate(data[p:])
	if err != nil {
		return nil, nil, err
	}
	p += used
	if p+8 > len(data) || le32(data[p:]) != crc(body) || le32(data[p+4:]) != uint32(len(body)) {
		return nil, nil, ErrData
	}
	return body, data[p+8:], nil
}
