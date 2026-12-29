package site

import (
	"strings"

	"siteb/internal/page"
)

// Facts is everything about one page that later builds reuse without
// reparsing it (spec m3 section 3). The cache stores Facts; URL and Dirs
// are derived from Path.
type Facts struct {
	Path        string
	URL         string
	Dirs        []string
	Hash        uint64
	Draft       bool
	Title       []byte
	Weight      int
	Tags        [][]byte
	Template    string
	TemplateOff int // -1 without a template: line
	Anchors     map[string]struct{}
	TOC         []byte // rendered table of contents
	Links       []page.LinkRef
	Terms       []page.TermCount // empty for drafts
	// Body is the rendered body of a published page with cross-reference
	// labels left out; Slots says where they go. HasBody is false for drafts.
	HasBody bool
	Body    []byte
	Slots   []page.Slot

	reparsed bool
	pg       *page.Page // the parsed page until its body is rendered
}

// setPath sets Path, URL and Dirs.
func (f *Facts) setPath(path string) {
	f.Path = path
	f.URL = page.URLOf(path)
	segs := strings.Split(f.URL, "/")
	f.Dirs = segs[:len(segs)-1]
}

func factsFromPage(p *page.Page, hash uint64) *Facts {
	f := &Facts{
		Path: p.Path, URL: p.URL, Dirs: p.Dirs, Hash: hash,
		Draft: p.Draft, Title: p.Title, Weight: p.Weight, Tags: p.Tags,
		Template: p.Template, TemplateOff: p.TemplateOff,
		Anchors: p.Anchors, TOC: page.AppendTOC(nil, p.TOC), Links: p.Links,
		reparsed: true, pg: p,
	}
	if !p.Draft {
		f.Terms = p.Terms
	}
	return f
}
