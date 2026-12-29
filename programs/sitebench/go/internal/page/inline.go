package page

import (
	"bytes"
	"sort"
)

// NodeKind is the type of an inline node.
type NodeKind uint8

const (
	Text NodeKind = iota + 1
	CodeSpan
	Em
	Strong
	Link
	Xref
)

// Node is an inline node.
type Node struct {
	Kind NodeKind
	// B is the text (Text), the verbatim content (CodeSpan), the
	// destination (Link) or the raw target (Xref).
	B    []byte
	Kids []Node // Em, Strong: content; Link: label
	Pos  int    // Link, Xref: position of the [ in the inline text
	Link int    // Link, Xref: index into the page's Links
}

// Inline is the inline content of a heading or paragraph: its lines joined
// with LF, a map from text positions to file offsets, and the parsed nodes.
type Inline struct {
	Text   []byte
	starts []int // text position where each source line starts
	offs   []int // file offset of each source line
	Nodes  []Node
	Slug   []byte // headings: the final (unique) slug
}

func newInline(segs []srcLine) *Inline {
	in := &Inline{starts: make([]int, len(segs)), offs: make([]int, len(segs))}
	if len(segs) == 1 {
		in.Text = segs[0].b
	} else {
		size := len(segs) - 1
		for _, s := range segs {
			size += len(s.b)
		}
		in.Text = make([]byte, 0, size)
	}
	pos := 0
	for k, s := range segs {
		in.starts[k], in.offs[k] = pos, s.off
		if len(segs) > 1 {
			if k > 0 {
				in.Text = append(in.Text, '\n')
			}
			in.Text = append(in.Text, s.b...)
		}
		pos += len(s.b) + 1
	}
	t := tokenizer{text: in.Text}
	in.Nodes = buildInline(t.tokenize(0, len(in.Text), true))
	return in
}

// Offset maps a position in Text to a file offset.
func (in *Inline) Offset(pos int) int {
	k := sort.SearchInts(in.starts, pos+1) - 1
	return in.offs[k] + pos - in.starts[k]
}

type tokKind uint8

const (
	tText tokKind = iota + 1
	tCode
	tXref
	tLink
	tStar
)

type tok struct {
	kind     tokKind
	b        []byte
	pos      int
	size     int
	canOpen  bool
	canClose bool
	label    []tok
}

func isPunct(c byte) bool {
	return c >= '!' && c <= '/' || c >= ':' && c <= '@' || c >= '[' && c <= '`' || c >= '{' && c <= '~'
}

// isSpecial reports whether c may start inline syntax.
func isSpecial(c byte) bool { return c == '\\' || c == '`' || c == '[' || c == '*' }

func isInlineWS(c byte) bool { return c == ' ' || c == '\t' || c == '\n' }

// search caches a forward search whose start position only grows, so that
// repeated failing attempts do not rescan the same bytes.
type search struct {
	from, at int // last query start and its result (-1: none)
	valid    bool
}

func (s *search) find(q int, f func(q int) int) int {
	if s.valid && q >= s.from && (s.at < 0 || s.at >= q) {
		return s.at
	}
	s.from, s.at, s.valid = q, f(q), true
	return s.at
}

type tokenizer struct {
	text []byte
	end  int
	// Caches for the top-level text (links allowed).
	dd, bad, paren search
	// codeFail[n]: a search for a closing run of n backticks failed, so
	// any later one fails too.
	codeFail map[int]bool
}

func (t *tokenizer) indexFrom(q int, sep []byte) int {
	if q > t.end {
		return -1
	}
	r := bytes.Index(t.text[q:t.end], sep)
	if r < 0 {
		return -1
	}
	return q + r
}

func (t *tokenizer) tokenize(start, end int, allowLinks bool) []tok {
	text := t.text
	var toks []tok
	// Pending text: while it is a contiguous run of the source it is the
	// range [as, ae) of text (no copy); otherwise it is the owned buf.
	var buf []byte
	as, ae, owned := 0, 0, false
	own := func() {
		if !owned {
			buf = append(make([]byte, 0, ae-as+16), text[as:ae]...)
			owned = true
		}
	}
	add := func(at, n int) { // the source bytes text[at:at+n]
		switch {
		case owned:
			buf = append(buf, text[at:at+n]...)
		case ae == as:
			as, ae = at, at+n
		case at == ae:
			ae += n
		default:
			own()
			buf = append(buf, text[at:at+n]...)
		}
	}
	flush := func() {
		if owned {
			toks = append(toks, tok{kind: tText, b: buf})
		} else if ae > as {
			toks = append(toks, tok{kind: tText, b: text[as:ae:ae]})
		}
		buf, as, ae, owned = nil, 0, 0, false
	}
	var codeFail map[int]bool
	i := start
	for i < end {
		c := text[i]
		switch {
		case c == '\\' && i+1 < end && isPunct(text[i+1]):
			own()
			buf = append(buf, text[i+1])
			i += 2
		case c == '`':
			n := 1
			for i+n < end && text[i+n] == '`' {
				n++
			}
			found := -1
			if !codeFail[n] {
				j := i + n
				for j < end {
					if text[j] != '`' {
						j++
						continue
					}
					m := 1
					for j+m < end && text[j+m] == '`' {
						m++
					}
					if m == n {
						found = j
						break
					}
					j += m
				}
				if found < 0 {
					if codeFail == nil {
						codeFail = map[int]bool{}
					}
					codeFail[n] = true
				}
			}
			if found >= 0 {
				flush()
				toks = append(toks, tok{kind: tCode, b: text[i+n : found]})
				i = found + n
			} else {
				add(i, n)
				i += n
			}
		case c == '[' && allowLinks:
			if x, ok := t.xref(i, end); ok {
				flush()
				toks = append(toks, x)
				i += 2 + len(x.b) + 2
				continue
			}
			if l, next, ok := t.link(i, end); ok {
				flush()
				toks = append(toks, l)
				i = next
				continue
			}
			add(i, 1)
			i++
		case c == '*':
			n := 1
			for i+n < end && text[i+n] == '*' {
				n++
			}
			flush()
			p := i
			for k := 0; k < n/2+n%2; k++ {
				s := 2
				if k == n/2 {
					s = 1
				}
				st := tok{kind: tStar, size: s}
				st.canOpen = p+s < end && !isInlineWS(text[p+s])
				st.canClose = p-1 >= start && !isInlineWS(text[p-1])
				toks = append(toks, st)
				p += s
			}
			i += n
		default:
			j := i + 1
			for j < end && !isSpecial(text[j]) {
				j++
			}
			add(i, j-i)
			i = j
		}
	}
	flush()
	return toks
}

// xref recognizes [[TARGET]] at i (only called with links allowed, so end
// is the end of the whole text).
func (t *tokenizer) xref(i, end int) (tok, bool) {
	text := t.text
	if !(i+1 < end && text[i+1] == '[') {
		return tok{}, false
	}
	t.end = end
	j := t.dd.find(i+2, func(q int) int { return t.indexFrom(q, []byte("]]")) })
	if j < 0 || j == i+2 {
		return tok{}, false
	}
	// TARGET has no space, tab, LF or ]: the first such byte from i+2
	// must be the ] at j.
	b := t.bad.find(i+2, func(q int) int {
		for k := q; k < end; k++ {
			if c := text[k]; c == ' ' || c == '\t' || c == '\n' || c == ']' {
				return k
			}
		}
		return -1
	})
	if b != j {
		return tok{}, false
	}
	return tok{kind: tXref, b: text[i+2 : j], pos: i}, true
}

// link recognizes [LABEL](DEST) at i; next is the position after it.
func (t *tokenizer) link(i, end int) (tok, int, bool) {
	text := t.text
	k, ok := i+1, false
	for k < end {
		ch := text[k]
		if ch == '\\' && k+1 < end {
			k += 2
			continue
		}
		if ch == '[' {
			break
		}
		if ch == ']' {
			ok = true
			break
		}
		k++
	}
	if !ok || !(k+1 < end && text[k+1] == '(') {
		return tok{}, 0, false
	}
	t.end = end
	m := t.paren.find(k+2, func(q int) int { return t.indexFrom(q, []byte(")")) })
	if m < 0 || m == k+2 {
		return tok{}, 0, false
	}
	dest := text[k+2 : m]
	for _, ch := range dest {
		if ch == ' ' || ch == '\t' || ch == '\n' || ch == '(' {
			return tok{}, 0, false
		}
	}
	label := t.tokenize(i+1, k, false)
	return tok{kind: tLink, b: dest, pos: i, label: label}, m + 1, true
}

// buildInline turns tokens into nodes, matching emphasis delimiters.
func buildInline(toks []tok) []Node {
	n := len(toks)
	// next[s-1][k]: index of the first star token of size s at or after k
	// that can close, or n.
	var next [2][]int32
	hasStar := false
	for _, t := range toks {
		if t.kind == tStar {
			hasStar = true
			break
		}
	}
	if hasStar {
		for s := 0; s < 2; s++ {
			nx := make([]int32, n+1)
			nx[n] = int32(n)
			for k := n - 1; k >= 0; k-- {
				nx[k] = nx[k+1]
				if toks[k].kind == tStar && toks[k].size == s+1 && toks[k].canClose {
					nx[k] = int32(k)
				}
			}
			next[s] = nx
		}
	}
	var out []Node
	var pend [][]byte // pending text pieces, merged into one node
	flush := func() {
		switch len(pend) {
		case 0:
			return
		case 1:
			out = append(out, Node{Kind: Text, B: pend[0]})
		default:
			size := 0
			for _, p := range pend {
				size += len(p)
			}
			b := make([]byte, 0, size)
			for _, p := range pend {
				b = append(b, p...)
			}
			out = append(out, Node{Kind: Text, B: b})
		}
		pend = pend[:0]
	}
	for i := 0; i < n; i++ {
		t := &toks[i]
		switch t.kind {
		case tText:
			pend = append(pend, t.b)
		case tStar:
			if t.canOpen && i+2 <= n {
				if j := int(next[t.size-1][i+2]); j < n {
					flush()
					kind := Em
					if t.size == 2 {
						kind = Strong
					}
					out = append(out, Node{Kind: kind, Kids: buildInline(toks[i+1 : j])})
					i = j
					continue
				}
			}
			if t.size == 2 {
				pend = append(pend, []byte("**"))
			} else {
				pend = append(pend, []byte("*"))
			}
		case tCode:
			flush()
			out = append(out, Node{Kind: CodeSpan, B: t.b})
		case tLink:
			flush()
			out = append(out, Node{Kind: Link, B: t.b, Pos: t.pos, Kids: buildInline(t.label)})
		case tXref:
			flush()
			out = append(out, Node{Kind: Xref, B: t.b, Pos: t.pos})
		}
	}
	flush()
	return out
}

// AppendPlain appends the plain text of nodes.
func AppendPlain(dst []byte, nodes []Node) []byte {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Text, CodeSpan, Xref:
			dst = append(dst, n.B...)
		case Em, Strong, Link:
			dst = AppendPlain(dst, n.Kids)
		}
	}
	return dst
}

// AppendSearch appends the search text of nodes.
func AppendSearch(dst []byte, nodes []Node) []byte {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Text:
			dst = append(dst, n.B...)
		case Em, Strong, Link:
			dst = AppendSearch(dst, n.Kids)
		default:
			dst = append(dst, ' ')
		}
	}
	return dst
}
