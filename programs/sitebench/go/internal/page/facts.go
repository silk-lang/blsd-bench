package page

import (
	"sort"
	"strconv"
	"strings"

	"siteb/internal/diag"
	"siteb/internal/text"
)

// TOCEntry is a level 2 or 3 heading.
type TOCEntry struct {
	Level int
	Slug  []byte
	Plain []byte
}

// LinkRef is an outbound link or cross-reference of a page.
type LinkRef struct {
	Xref bool
	Dest []byte // link destination or cross-reference target
	Off  int    // file offset of the [ (or [[)
}

// TermCount is a search term and its count in one page.
type TermCount struct {
	Term  string
	Count int
}

// Page is one parsed page and the facts derived from it. Everything the
// global phases (link resolution, navigation, sitemap, search) need is in
// the facts; only rendering uses Blocks.
type Page struct {
	Path string // relative to SRC, e.g. "content/a/b.md"
	URL  string // e.g. "a/b.html"
	Dirs []string
	Meta
	Blocks  []Block
	Anchors map[string]struct{}
	TOC     []TOCEntry
	Links   []LinkRef // in offset order; Node.Link indexes this
	Terms   []TermCount
}

// URLOf returns the URL of the page at path "content/P.md".
func URLOf(path string) string {
	return path[len("content/"):len(path)-len(".md")] + ".html"
}

// Parse validates and parses one page (UTF-8 already checked) and derives
// its facts.
func Parse(path string, data []byte, isPageTemplate func(string) bool) (*Page, *diag.Error) {
	lines := text.SplitLines(data)
	meta, d := ParseFrontMatter(lines, path, len(data), isPageTemplate)
	if d != nil {
		return nil, d
	}
	blocks, d := ParseBody(lines[meta.End:], path)
	if d != nil {
		return nil, d
	}
	p := &Page{Path: path, URL: URLOf(path), Meta: meta, Blocks: blocks}
	segs := strings.Split(p.URL, "/")
	p.Dirs = segs[:len(segs)-1]
	p.deriveFacts()
	return p, nil
}

// walk calls fn for every block in document order (containers first).
func walk(blocks []Block, fn func(b *Block)) {
	for i := range blocks {
		b := &blocks[i]
		fn(b)
		switch b.Kind {
		case Quote:
			walk(b.Kids, fn)
		case List:
			for _, item := range b.Items {
				walk(item, fn)
			}
		}
	}
}

func collectLinks(nodes []Node, in *Inline, out []*Node, offs []int) ([]*Node, []int) {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Link, Xref:
			out = append(out, n)
			offs = append(offs, in.Offset(n.Pos))
			if n.Kind == Link {
				out, offs = collectLinks(n.Kids, in, out, offs)
			}
		case Em, Strong:
			out, offs = collectLinks(n.Kids, in, out, offs)
		}
	}
	return out, offs
}

func (p *Page) deriveFacts() {
	p.Anchors = map[string]struct{}{}
	var nodes []*Node
	var offs []int
	index := map[string]int{} // term -> position in p.Terms
	var buf, wbuf []byte
	walk(p.Blocks, func(b *Block) {
		if b.Kind != Heading && b.Kind != Paragraph {
			return
		}
		in := b.Inl
		if b.Kind == Heading {
			plain := AppendPlain(nil, in.Nodes)
			base := text.Slug(plain)
			s := base
			for k := 2; ; k++ {
				if _, used := p.Anchors[string(s)]; !used {
					break
				}
				s = strconv.AppendInt(append(append(s[:0:0], base...), '-'), int64(k), 10)
			}
			p.Anchors[string(s)] = struct{}{}
			in.Slug = s
			if b.Level == 2 || b.Level == 3 {
				p.TOC = append(p.TOC, TOCEntry{b.Level, s, plain})
			}
		}
		nodes, offs = collectLinks(in.Nodes, in, nodes, offs)
		buf = AppendSearch(buf[:0], in.Nodes)
		wbuf = text.Words(buf, wbuf, func(w []byte) {
			if k, ok := index[string(w)]; ok {
				p.Terms[k].Count++
			} else {
				t := string(w)
				index[t] = len(p.Terms)
				p.Terms = append(p.Terms, TermCount{Term: t, Count: 1})
			}
		})
	})
	order := make([]int, len(nodes))
	for i := range order {
		order[i] = i
	}
	sort.SliceStable(order, func(a, b int) bool { return offs[order[a]] < offs[order[b]] })
	p.Links = make([]LinkRef, len(nodes))
	for k, i := range order {
		n := nodes[i]
		n.Link = k
		p.Links[k] = LinkRef{Xref: n.Kind == Xref, Dest: n.B, Off: offs[i]}
	}
}
