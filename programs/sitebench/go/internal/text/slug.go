package text

// AppendSlug appends the slug of the unescaped heading text s to dst
// (spec section 3, Slugs).
func AppendSlug(dst, s []byte) []byte {
	base := len(dst)
	for _, c := range s {
		switch {
		case c >= 'A' && c <= 'Z':
			c += 'a' - 'A'
		case c >= 'a' && c <= 'z', c >= '0' && c <= '9', c == '_', c >= 0x80:
		case c == '-', c == ' ', c == '\t', c == '\n':
			c = '-'
		default:
			continue
		}
		// Collapse runs of '-' and drop a leading '-'.
		if c == '-' && (len(dst) == base || dst[len(dst)-1] == '-') {
			continue
		}
		dst = append(dst, c)
	}
	if len(dst) > base && dst[len(dst)-1] == '-' {
		dst = dst[:len(dst)-1]
	}
	if len(dst) == base {
		dst = append(dst, "section"...)
	}
	return dst
}

// Slug returns the slug of s.
func Slug(s []byte) []byte { return AppendSlug(nil, s) }
