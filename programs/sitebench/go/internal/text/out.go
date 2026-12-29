package text

// AppendXMLEscaped appends s escaped with the text rule plus ' as &apos;.
func AppendXMLEscaped(dst, s []byte) []byte {
	start := 0
	for i, c := range s {
		var rep string
		switch c {
		case '&':
			rep = "&amp;"
		case '<':
			rep = "&lt;"
		case '>':
			rep = "&gt;"
		case '"':
			rep = "&quot;"
		case '\'':
			rep = "&apos;"
		default:
			continue
		}
		dst = append(dst, s[start:i]...)
		dst = append(dst, rep...)
		start = i + 1
	}
	return append(dst, s[start:]...)
}

const hexDigits = "0123456789abcdef"

// AppendJSONString appends s as a JSON string: " and \ escaped with a
// backslash, bytes below 0x20 as \u00xx, everything else copied.
func AppendJSONString(dst, s []byte) []byte {
	dst = append(dst, '"')
	start := 0
	for i, c := range s {
		if c >= 0x20 && c != '"' && c != '\\' {
			continue
		}
		dst = append(dst, s[start:i]...)
		switch c {
		case '"':
			dst = append(dst, '\\', '"')
		case '\\':
			dst = append(dst, '\\', '\\')
		default:
			dst = append(dst, '\\', 'u', '0', '0', hexDigits[c>>4], hexDigits[c&15])
		}
		start = i + 1
	}
	dst = append(dst, s[start:]...)
	return append(dst, '"')
}

// Words calls fn for every search word of s: maximal runs of ASCII letters,
// ASCII digits or bytes >= 0x80, ASCII upper case folded, at least 2 bytes.
// The slice passed to fn is only valid during the call.
func Words(s []byte, buf []byte, fn func(w []byte)) []byte {
	buf = buf[:0]
	for _, c := range s {
		switch {
		case c >= 'A' && c <= 'Z':
			buf = append(buf, c+32)
		case c >= 'a' && c <= 'z', c >= '0' && c <= '9', c >= 0x80:
			buf = append(buf, c)
		default:
			if len(buf) >= 2 {
				fn(buf)
			}
			buf = buf[:0]
		}
	}
	if len(buf) >= 2 {
		fn(buf)
	}
	return buf
}

// IsName reports whether s is non-empty and only a-z, 0-9, _ and -.
func IsName(s []byte) bool {
	if len(s) == 0 {
		return false
	}
	for _, c := range s {
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '_' || c == '-') {
			return false
		}
	}
	return true
}

func isKeyByte(c byte) bool {
	return c >= 'a' && c <= 'z' || c >= 'A' && c <= 'Z' || c >= '0' && c <= '9' || c == '_' || c == '-'
}

// ParseEntry parses a `key: value` line. ok is false when the line is not
// a valid entry.
func ParseEntry(l []byte) (key, value []byte, ok bool) {
	k := 0
	for k < len(l) && isKeyByte(l[k]) {
		k++
	}
	if k == 0 || k == len(l) || l[k] != ':' {
		return nil, nil, false
	}
	rest := l[k+1:]
	if len(rest) > 0 && !IsSpaceTab(rest[0]) {
		return nil, nil, false
	}
	return l[:k], TrimSpaceTab(rest), true
}
