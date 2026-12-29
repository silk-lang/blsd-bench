package page

import (
	"siteb/internal/diag"
	"siteb/internal/text"
)

// MaxDepth is the deepest allowed container content.
const MaxDepth = 8

// Kind is the type of a block.
type Kind uint8

const (
	Heading Kind = iota + 1
	Paragraph
	Code
	Quote
	List
)

// Block is one node of the body's block tree.
type Block struct {
	Kind  Kind
	Off   int // offset of the block's first line (inside its container)
	Level int // Heading: 1-6
	// Inl is the inline content of a heading or paragraph.
	Inl *Inline
	// Code: language (possibly empty) and the verbatim lines.
	Lang  []byte
	Lines [][]byte
	// Quote: content blocks.
	Kids []Block
	// List: one block list per item.
	Items   [][]Block
	Ordered bool
	Start   int
}

// srcLine is a line of a container's content with its file offset.
type srcLine struct {
	off int
	b   []byte
}

func headingOf(l []byte) (level, start int, t []byte, ok bool) {
	n := 0
	for n < len(l) && l[n] == '#' {
		n++
	}
	if n < 1 || n > 6 || (n < len(l) && !text.IsSpaceTab(l[n])) {
		return 0, 0, nil, false
	}
	s := n
	for s < len(l) && text.IsSpaceTab(l[s]) {
		s++
	}
	return n, s, text.TrimSpaceTab(l[n:]), true
}

func fenceOf(l []byte) int {
	n := 0
	for n < len(l) && l[n] == '`' {
		n++
	}
	if n >= 3 {
		return n
	}
	return 0
}

func indentOf(l []byte) int {
	i := 0
	for i < len(l) && l[i] == ' ' {
		i++
	}
	return i
}

type marker struct {
	indent  int
	ordered bool
	num     int
	col     int // content column C
}

func listMarker(l []byte) (marker, bool) {
	i := indentOf(l)
	rest := l[i:]
	if len(rest) == 0 {
		return marker{}, false
	}
	var mk marker
	m := 0
	if rest[0] == '-' || rest[0] == '*' {
		m = 1
	} else {
		d := 0
		for d < len(rest) && d < 9 && rest[d] >= '0' && rest[d] <= '9' {
			mk.num = mk.num*10 + int(rest[d]-'0')
			d++
		}
		if d == 0 || d >= len(rest) || rest[d] != '.' {
			return marker{}, false
		}
		m, mk.ordered = d+1, true
	}
	if len(rest) > m && rest[m] != ' ' {
		return marker{}, false
	}
	mk.indent, mk.col = i, i+m+1
	return mk, true
}

func isBlockStart(l []byte) bool {
	if fenceOf(l) > 0 || (len(l) > 0 && l[0] == '>') {
		return true
	}
	if _, _, _, ok := headingOf(l); ok {
		return true
	}
	_, ok := listMarker(l)
	return ok
}

// isPySpace matches the bytes Python's bytes.split() splits at; the
// reference takes the fence language with info.split()[0].
func isPySpace(c byte) bool {
	return c == ' ' || c == '\t' || c == '\n' || c == '\r' || c == 0x0b || c == 0x0c
}

func fenceLang(info []byte) []byte {
	i := 0
	for i < len(info) && isPySpace(info[i]) {
		i++
	}
	j := i
	for j < len(info) && !isPySpace(info[j]) {
		j++
	}
	return info[i:j]
}

func isFenceClose(l []byte, n int) bool {
	j := len(l)
	for j > 0 && text.IsSpaceTab(l[j-1]) {
		j--
	}
	if j < n {
		return false
	}
	for _, c := range l[:j] {
		if c != '`' {
			return false
		}
	}
	return true
}

type blockParser struct {
	path string
}

// ParseBody parses the body lines into blocks.
func ParseBody(lines []text.Line, path string) ([]Block, *diag.Error) {
	src := make([]srcLine, len(lines))
	for i, l := range lines {
		src[i] = srcLine{l.Off(), l.Text}
	}
	p := blockParser{path: path}
	return p.parse(src, 0)
}

func (p *blockParser) parse(lines []srcLine, depth int) ([]Block, *diag.Error) {
	var blocks []Block
	i, n := 0, len(lines)
	for i < n {
		off, line := lines[i].off, lines[i].b
		if text.IsBlank(line) {
			i++
			continue
		}
		if ft := fenceOf(line); ft > 0 {
			j := i + 1
			for j < n && !isFenceClose(lines[j].b, ft) {
				j++
			}
			if j >= n {
				return nil, diag.New(diag.UnclosedFence, p.path, off)
			}
			code := make([][]byte, 0, j-i-1)
			for _, l := range lines[i+1 : j] {
				code = append(code, l.b)
			}
			blocks = append(blocks, Block{Kind: Code, Off: off, Lang: fenceLang(text.TrimSpaceTab(line[ft:])), Lines: code})
			i = j + 1
			continue
		}
		if level, start, t, ok := headingOf(line); ok {
			blocks = append(blocks, Block{Kind: Heading, Off: off, Level: level,
				Inl: newInline([]srcLine{{off + start, t}})})
			i++
			continue
		}
		if line[0] == '>' {
			if depth+1 > MaxDepth {
				return nil, diag.New(diag.TooDeep, p.path, off)
			}
			j := i
			for j < n && len(lines[j].b) > 0 && lines[j].b[0] == '>' {
				j++
			}
			sub := make([]srcLine, 0, j-i)
			for _, l := range lines[i:j] {
				cut := 1
				if len(l.b) > 1 && l.b[1] == ' ' {
					cut = 2
				}
				sub = append(sub, srcLine{l.off + cut, l.b[cut:]})
			}
			kids, d := p.parse(sub, depth+1)
			if d != nil {
				return nil, d
			}
			blocks = append(blocks, Block{Kind: Quote, Off: off, Kids: kids})
			i = j
			continue
		}
		if mk, ok := listMarker(line); ok {
			if depth+1 > MaxDepth {
				return nil, diag.New(diag.TooDeep, p.path, off)
			}
			b := Block{Kind: List, Off: off, Ordered: mk.ordered, Start: mk.num}
			for {
				item, j, d := p.listItem(lines, i, depth)
				if d != nil {
					return nil, d
				}
				b.Items = append(b.Items, item)
				k := j
				for k < n && text.IsBlank(lines[k].b) {
					k++
				}
				if k < n {
					if nm, ok := listMarker(lines[k].b); ok && nm.indent == mk.indent && nm.ordered == mk.ordered {
						i = k
						continue
					}
				}
				i = j
				break
			}
			blocks = append(blocks, b)
			continue
		}
		var segs []srcLine
		for i < n {
			l := lines[i]
			if text.IsBlank(l.b) || (len(segs) > 0 && isBlockStart(l.b)) {
				break
			}
			lead := 0
			for lead < len(l.b) && text.IsSpaceTab(l.b[lead]) {
				lead++
			}
			segs = append(segs, srcLine{l.off + lead, text.TrimSpaceTab(l.b)})
			i++
		}
		blocks = append(blocks, Block{Kind: Paragraph, Off: segs[0].off, Inl: newInline(segs)})
	}
	return blocks, nil
}

// listItem parses the item whose marker line is lines[i]. It returns the
// item's blocks and the index of the first line after the item.
func (p *blockParser) listItem(lines []srcLine, i, depth int) ([]Block, int, *diag.Error) {
	n := len(lines)
	mk, _ := listMarker(lines[i].b)
	c := mk.col
	first := lines[i]
	var fb []byte
	if len(first.b) > c {
		fb = first.b[c:]
	}
	content := []srcLine{{first.off + c, fb}}
	j := i + 1
	for j < n {
		l := lines[j]
		if text.IsBlank(l.b) {
			k := j
			for k < n && text.IsBlank(lines[k].b) {
				k++
			}
			if k < n && indentOf(lines[k].b) >= c {
				for _, bl := range lines[j:k] {
					cut := min(c, len(bl.b))
					content = append(content, srcLine{bl.off + cut, bl.b[cut:]})
				}
				j = k
				continue
			}
			break
		}
		if indentOf(l.b) >= c {
			content = append(content, srcLine{l.off + c, l.b[c:]})
			j++
			continue
		}
		break
	}
	item, d := p.parse(content, depth+1)
	return item, j, d
}
