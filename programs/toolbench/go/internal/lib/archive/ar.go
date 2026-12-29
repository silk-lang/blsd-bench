package archive

import "strconv"

// ArMagic starts every ar archive.
const ArMagic = "!<arch>\n"

// ArMember is one ar member.
type ArMember struct {
	Name string
	Data []byte
}

func trimRightSpaces(b []byte) []byte {
	for len(b) > 0 && b[len(b)-1] == ' ' {
		b = b[:len(b)-1]
	}
	return b
}

// ParseAr returns the members of an ar archive, or ErrData.
func ParseAr(data []byte) ([]ArMember, error) {
	if len(data) < 8 || string(data[:8]) != ArMagic {
		return nil, ErrData
	}
	var members []ArMember
	pos, n := 8, len(data)
	for pos < n {
		if n-pos < 60 {
			return nil, ErrData
		}
		h := data[pos : pos+60]
		if h[58] != '`' || h[59] != '\n' {
			return nil, ErrData
		}
		name := trimRightSpaces(h[0:16])
		if len(name) > 0 && name[len(name)-1] == '/' {
			name = name[:len(name)-1]
		}
		sf := trimRightSpaces(h[48:58])
		if len(sf) == 0 {
			return nil, ErrData
		}
		size := 0
		for _, c := range sf {
			if c < '0' || c > '9' {
				return nil, ErrData
			}
			size = size*10 + int(c-'0')
		}
		pos += 60
		if pos+size > n {
			return nil, ErrData
		}
		members = append(members, ArMember{string(name), data[pos : pos+size]})
		pos += size + size&1
	}
	return members, nil
}

func pad(s string, width int) string {
	for len(s) < width {
		s += " "
	}
	return s
}

// SerializeAr returns the archive of members.
func SerializeAr(members []ArMember) []byte {
	out := []byte(ArMagic)
	for _, m := range members {
		out = append(out, pad(m.Name+"/", 16)+pad("0", 12)+pad("0", 6)+pad("0", 6)+pad("644", 8)+
			pad(strconv.Itoa(len(m.Data)), 10)+"`\n"...)
		out = append(out, m.Data...)
		if len(m.Data)&1 == 1 {
			out = append(out, '\n')
		}
	}
	return out
}
