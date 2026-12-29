// Package page parses a page (front matter and Markdown body) into a block
// tree with source offsets, derives the page facts and renders the body.
package page

import (
	"siteb/internal/diag"
	"siteb/internal/text"
)

// Meta is the parsed front matter.
type Meta struct {
	Title    []byte
	Weight   int
	Tags     [][]byte
	Draft    bool
	Template string
	// TemplateOff is the offset of the template: line, or -1 without one.
	TemplateOff int
	// End is the index of the first body line.
	End int
}

func isDelim(l []byte) bool { return len(l) == 3 && l[0] == '-' && l[1] == '-' && l[2] == '-' }

func parseInt(v []byte) (int, bool) {
	d := v
	neg := len(d) > 0 && d[0] == '-'
	if neg {
		d = d[1:]
	}
	if len(d) == 0 || len(d) > 7 || (len(d) > 1 && d[0] == '0') || (neg && len(d) == 1 && d[0] == '0') {
		return 0, false
	}
	n := 0
	for _, c := range d {
		if c < '0' || c > '9' {
			return 0, false
		}
		n = n*10 + int(c-'0')
	}
	if n > 1000000 {
		return 0, false
	}
	if neg {
		n = -n
	}
	return n, true
}

func trimSpaces(b []byte) []byte {
	i, j := 0, len(b)
	for i < j && b[i] == ' ' {
		i++
	}
	for j > i && b[j-1] == ' ' {
		j--
	}
	return b[i:j]
}

func isTag(s []byte) bool {
	if len(s) == 0 {
		return false
	}
	for _, c := range s {
		if !(c >= 'a' && c <= 'z' || c >= '0' && c <= '9' || c == '-') {
			return false
		}
	}
	return true
}

func parseTags(v []byte) ([][]byte, bool) {
	if len(v) < 2 || v[0] != '[' || v[len(v)-1] != ']' {
		return nil, false
	}
	inner := v[1 : len(v)-1]
	if len(trimSpaces(inner)) == 0 {
		return nil, true
	}
	var tags [][]byte
	seen := map[string]struct{}{}
	for start := 0; ; {
		end := start
		for end < len(inner) && inner[end] != ',' {
			end++
		}
		t := trimSpaces(inner[start:end])
		if !isTag(t) {
			return nil, false
		}
		if _, dup := seen[string(t)]; dup {
			return nil, false
		}
		seen[string(t)] = struct{}{}
		tags = append(tags, t)
		if end == len(inner) {
			break
		}
		start = end + 1
	}
	return tags, true
}

// ParseFrontMatter parses the front matter at the start of lines. path is
// used in diagnostics; size is the file length (offset of a missing close).
// isPageTemplate reports whether a name is a page template.
func ParseFrontMatter(lines []text.Line, path string, size int, isPageTemplate func(string) bool) (Meta, *diag.Error) {
	m := Meta{Template: "page", TemplateOff: -1}
	if len(lines) == 0 || !isDelim(lines[0].Text) {
		return m, diag.New(diag.FrontMatter, path, 0)
	}
	const (
		hTitle = 1 << iota
		hWeight
		hTags
		hDraft
		hTemplate
	)
	have := 0
	for i := 1; i < len(lines); i++ {
		l := lines[i].Text
		off := lines[i].Off()
		if isDelim(l) {
			if have&hTitle == 0 {
				return m, diag.New(diag.MissingTitle, path, off)
			}
			m.End = i + 1
			return m, nil
		}
		if text.IsBlank(l) {
			continue
		}
		key, v, ok := text.ParseEntry(l)
		if !ok {
			return m, diag.New(diag.FrontMatter, path, off)
		}
		var bit int
		switch string(key) {
		case "title":
			bit = hTitle
		case "weight":
			bit = hWeight
		case "tags":
			bit = hTags
		case "draft":
			bit = hDraft
		case "template":
			bit = hTemplate
		}
		if bit == 0 || have&bit != 0 {
			return m, diag.New(diag.FrontMatter, path, off)
		}
		have |= bit
		switch bit {
		case hTitle:
			m.Title, ok = v, len(v) > 0
		case hWeight:
			m.Weight, ok = parseInt(v)
		case hTags:
			m.Tags, ok = parseTags(v)
		case hDraft:
			ok = string(v) == "true" || string(v) == "false"
			m.Draft = string(v) == "true"
		case hTemplate:
			m.Template = string(v)
			m.TemplateOff = off
			ok = isPageTemplate(m.Template)
		}
		if !ok {
			return m, diag.New(diag.BadValue, path, off)
		}
	}
	return m, diag.New(diag.FrontMatter, path, size)
}
