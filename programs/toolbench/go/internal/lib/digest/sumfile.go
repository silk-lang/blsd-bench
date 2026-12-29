package digest

import "strconv"

const hexDigits = "0123456789abcdef"

// Hex returns the lowercase hexadecimal form of sum.
func Hex(sum []byte) string {
	out := make([]byte, 0, 2*len(sum))
	for _, b := range sum {
		out = append(out, hexDigits[b>>4], hexDigits[b&15])
	}
	return string(out)
}

// Escape returns the line prefix ("\\" or "") and the printed form of a
// name in a checksum line: a name containing '\' or LF is escaped.
func Escape(name string) (string, string) {
	prefix := ""
	esc := make([]byte, 0, len(name))
	for i := 0; i < len(name); i++ {
		switch name[i] {
		case '\\':
			esc, prefix = append(esc, '\\', '\\'), "\\"
		case '\n':
			esc, prefix = append(esc, '\\', 'n'), "\\"
		default:
			esc = append(esc, name[i])
		}
	}
	return prefix, string(esc)
}

// SumLine returns the "HEX  NAME" line of a checksum listing (with LF).
func SumLine(sum []byte, name string) string {
	prefix, shown := Escape(name)
	return prefix + Hex(sum) + "  " + shown + "\n"
}

// ParseCheck parses a check line "HEX  NAME" or "HEX *NAME" (optionally
// with a leading '\' that makes NAME escaped) for a digest of size bytes.
// It returns the lowercase hex and the name.
func ParseCheck(line []byte, size int) (string, string, bool) {
	escaped := len(line) > 0 && line[0] == '\\'
	if escaped {
		line = line[1:]
	}
	n := 2 * size
	if len(line) < n+2 || line[n] != ' ' || line[n+1] != ' ' && line[n+1] != '*' {
		return "", "", false
	}
	hex := make([]byte, n)
	for i := 0; i < n; i++ {
		c := line[i]
		switch {
		case c >= '0' && c <= '9', c >= 'a' && c <= 'f':
		case c >= 'A' && c <= 'F':
			c += 'a' - 'A'
		default:
			return "", "", false
		}
		hex[i] = c
	}
	name := line[n+2:]
	if len(name) == 0 {
		return "", "", false
	}
	if !escaped {
		return string(hex), string(name), true
	}
	var out []byte
	for i := 0; i < len(name); i++ {
		if name[i] != '\\' {
			out = append(out, name[i])
			continue
		}
		if i++; i == len(name) {
			return "", "", false
		}
		switch name[i] {
		case '\\':
			out = append(out, '\\')
		case 'n':
			out = append(out, '\n')
		default:
			return "", "", false
		}
	}
	return string(hex), string(out), true
}

// Warnings returns the -c warning texts for the non-zero counts.
func Warnings(badLines, unread, mismatched int) []string {
	var out []string
	plural := func(n int, one, many string) string {
		if n == 1 {
			return "WARNING: 1 " + one
		}
		return "WARNING: " + strconv.Itoa(n) + " " + many
	}
	if badLines > 0 {
		out = append(out, plural(badLines, "line is improperly formatted", "lines are improperly formatted"))
	}
	if unread > 0 {
		out = append(out, plural(unread, "listed file could not be read", "listed files could not be read"))
	}
	if mismatched > 0 {
		out = append(out, plural(mismatched, "computed checksum did NOT match", "computed checksums did NOT match"))
	}
	return out
}
