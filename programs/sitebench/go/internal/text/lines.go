package text

import "bytes"

// Span is a half-open byte range [Start, End) in an original file.
type Span struct {
	Start, End int
}

// Line is one line of a file: its bytes without the LF (and without a CR
// directly before the LF), and its span in the file, which excludes the
// line terminator.
type Line struct {
	Text []byte
	Span Span
}

// Off is the offset of the line's first byte in the file.
func (l Line) Off() int { return l.Span.Start }

// SplitLines splits data at LF. A CR immediately before an LF is removed
// from that line. A final line without LF is still a line; an empty input
// has no lines. The returned slices alias data.
func SplitLines(data []byte) []Line {
	lines := make([]Line, 0, bytes.Count(data, []byte{'\n'})+1)
	pos, n := 0, len(data)
	for pos < n {
		nl := bytes.IndexByte(data[pos:], '\n')
		end := n
		if nl >= 0 {
			end = pos + nl
		}
		lend := end
		if nl >= 0 && lend > pos && data[lend-1] == '\r' {
			lend--
		}
		lines = append(lines, Line{Text: data[pos:lend:lend], Span: Span{pos, lend}})
		if nl < 0 {
			break
		}
		pos = end + 1
	}
	return lines
}

// IsSpaceTab reports whether c is a space or a tab.
func IsSpaceTab(c byte) bool { return c == ' ' || c == '\t' }

// TrimSpaceTab removes leading and trailing spaces and tabs.
func TrimSpaceTab(b []byte) []byte {
	i, j := 0, len(b)
	for i < j && IsSpaceTab(b[i]) {
		i++
	}
	for j > i && IsSpaceTab(b[j-1]) {
		j--
	}
	return b[i:j]
}

// IsBlank reports whether b is empty or only spaces and tabs.
func IsBlank(b []byte) bool {
	for _, c := range b {
		if !IsSpaceTab(c) {
			return false
		}
	}
	return true
}
