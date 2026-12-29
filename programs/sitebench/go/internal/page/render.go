package page

import (
	"strconv"

	"siteb/internal/text"
)

// Resolved is the rendering of one link: its href and, for a
// cross-reference, the target page's path (its label is the target's title,
// filled in later through a Slot).
type Resolved struct {
	Href   []byte
	Target string
}

// Slot marks where a cross-reference label (the escaped title of the page
// at Target) goes in a rendered body: before byte Pos.
type Slot struct {
	Pos    int
	Target string
}

// AppendBody appends the rendered blocks joined with LF. res holds the
// resolved links of the page, indexed like Page.Links. Cross-reference
// labels are not written; a Slot is appended to slots for each instead.
func AppendBody(dst []byte, blocks []Block, res []Resolved, slots *[]Slot) []byte {
	for i := range blocks {
		if i > 0 {
			dst = append(dst, '\n')
		}
		dst = appendBlock(dst, &blocks[i], res, slots)
	}
	return dst
}

// FillBody appends body with each slot replaced by the escaped title that
// titleOf returns for its target.
func FillBody(dst, body []byte, slots []Slot, titleOf func(string) []byte) []byte {
	prev := 0
	for _, s := range slots {
		dst = append(dst, body[prev:s.Pos]...)
		dst = text.AppendEscaped(dst, titleOf(s.Target))
		prev = s.Pos
	}
	return append(dst, body[prev:]...)
}

func appendBlock(dst []byte, b *Block, res []Resolved, slots *[]Slot) []byte {
	switch b.Kind {
	case Heading:
		lvl := byte('0' + b.Level)
		dst = append(dst, '<', 'h', lvl)
		dst = append(dst, ` id="`...)
		dst = append(dst, b.Inl.Slug...)
		dst = append(dst, '"', '>')
		dst = AppendInline(dst, b.Inl.Nodes, res, slots)
		dst = append(dst, '<', '/', 'h', lvl, '>')
	case Paragraph:
		dst = append(dst, "<p>"...)
		dst = AppendInline(dst, b.Inl.Nodes, res, slots)
		dst = append(dst, "</p>"...)
	case Code:
		dst = append(dst, "<pre><code"...)
		if len(b.Lang) > 0 {
			dst = append(dst, ` class="language-`...)
			dst = text.AppendEscaped(dst, b.Lang)
			dst = append(dst, '"')
		}
		dst = append(dst, '>')
		for _, l := range b.Lines {
			dst = text.AppendEscaped(dst, l)
			dst = append(dst, '\n')
		}
		dst = append(dst, "</code></pre>"...)
	case Quote:
		if len(b.Kids) == 0 {
			return append(dst, "<blockquote></blockquote>"...)
		}
		dst = append(dst, "<blockquote>\n"...)
		dst = AppendBody(dst, b.Kids, res, slots)
		dst = append(dst, "\n</blockquote>"...)
	case List:
		switch {
		case !b.Ordered:
			dst = append(dst, "<ul>\n"...)
		case b.Start == 1:
			dst = append(dst, "<ol>\n"...)
		default:
			dst = append(dst, `<ol start="`...)
			dst = strconv.AppendInt(dst, int64(b.Start), 10)
			dst = append(dst, "\">\n"...)
		}
		for k, item := range b.Items {
			if k > 0 {
				dst = append(dst, '\n')
			}
			dst = append(dst, "<li>"...)
			for idx := range item {
				if idx > 0 {
					dst = append(dst, '\n')
				}
				if c := &item[idx]; idx == 0 && c.Kind == Paragraph {
					dst = AppendInline(dst, c.Inl.Nodes, res, slots)
				} else {
					dst = appendBlock(dst, c, res, slots)
				}
			}
			dst = append(dst, "</li>"...)
		}
		if b.Ordered {
			dst = append(dst, "\n</ol>"...)
		} else {
			dst = append(dst, "\n</ul>"...)
		}
	}
	return dst
}

// AppendInline renders inline nodes (cross-reference labels as slots).
func AppendInline(dst []byte, nodes []Node, res []Resolved, slots *[]Slot) []byte {
	for i := range nodes {
		n := &nodes[i]
		switch n.Kind {
		case Text:
			dst = text.AppendEscaped(dst, n.B)
		case CodeSpan:
			dst = append(dst, "<code>"...)
			dst = text.AppendEscaped(dst, n.B)
			dst = append(dst, "</code>"...)
		case Em:
			dst = append(dst, "<em>"...)
			dst = AppendInline(dst, n.Kids, res, slots)
			dst = append(dst, "</em>"...)
		case Strong:
			dst = append(dst, "<strong>"...)
			dst = AppendInline(dst, n.Kids, res, slots)
			dst = append(dst, "</strong>"...)
		case Link, Xref:
			r := &res[n.Link]
			dst = append(dst, `<a href="`...)
			dst = text.AppendEscaped(dst, r.Href)
			dst = append(dst, '"', '>')
			if n.Kind == Link {
				dst = AppendInline(dst, n.Kids, res, slots)
			} else {
				*slots = append(*slots, Slot{Pos: len(dst), Target: r.Target})
			}
			dst = append(dst, "</a>"...)
		}
	}
	return dst
}

// AppendTOC appends the table of contents (empty without entries).
func AppendTOC(dst []byte, toc []TOCEntry) []byte {
	if len(toc) == 0 {
		return dst
	}
	dst = append(dst, "<ul class=\"toc\">\n"...)
	for _, e := range toc {
		dst = append(dst, `<li class="toc-`...)
		dst = append(dst, byte('0'+e.Level))
		dst = append(dst, `"><a href="#`...)
		dst = append(dst, e.Slug...)
		dst = append(dst, `">`...)
		dst = text.AppendEscaped(dst, e.Plain)
		dst = append(dst, "</a></li>\n"...)
	}
	return append(dst, "</ul>"...)
}
