package text

// AppendEscaped appends s to dst with &, <, > and " replaced by entities.
func AppendEscaped(dst, s []byte) []byte {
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
		default:
			continue
		}
		dst = append(dst, s[start:i]...)
		dst = append(dst, rep...)
		start = i + 1
	}
	return append(dst, s[start:]...)
}

// Escape returns an escaped copy of s.
func Escape(s []byte) []byte {
	return AppendEscaped(make([]byte, 0, len(s)+len(s)/8), s)
}
