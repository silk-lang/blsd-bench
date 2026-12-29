package site

import (
	"strconv"

	"siteb/internal/tmpl"
)

// Runtime template scopes (spec m2 section 8).

type siteScope struct {
	title, baseURL []byte
}

func (s *siteScope) get(name string) (tmpl.Value, bool) {
	switch name {
	case "site_title":
		return tmpl.Value{Kind: tmpl.Str, B: s.title}, true
	case "base_url":
		return tmpl.Value{Kind: tmpl.Str, B: s.baseURL}, true
	}
	return tmpl.Value{}, false
}

type tagScope struct{ name []byte }

func (t tagScope) Get(name string) (tmpl.Value, bool) {
	if name == "name" {
		return tmpl.Value{Kind: tmpl.Str, B: t.name}, true
	}
	return tmpl.Value{}, false
}

func tagList(tags [][]byte) tmpl.Value {
	l := make([]tmpl.Scope, len(tags))
	for i, t := range tags {
		l[i] = tagScope{t}
	}
	return tmpl.Value{Kind: tmpl.List, List: l}
}

func rootOf(p *Facts) []byte {
	b := make([]byte, 0, 3*len(p.Dirs))
	for range p.Dirs {
		b = append(b, "../"...)
	}
	return b
}

type pageScope struct {
	site      *siteScope
	p         *Facts
	body, toc []byte
}

func (s *pageScope) Get(name string) (tmpl.Value, bool) {
	p := s.p
	switch name {
	case "root":
		return tmpl.Value{Kind: tmpl.Str, B: rootOf(p)}, true
	case "url":
		return tmpl.Value{Kind: tmpl.Str, B: []byte(p.URL)}, true
	case "title":
		return tmpl.Value{Kind: tmpl.Str, B: p.Title}, true
	case "weight":
		return tmpl.Value{Kind: tmpl.Str, B: strconv.AppendInt(nil, int64(p.Weight), 10)}, true
	case "body":
		return tmpl.Value{Kind: tmpl.Frag, B: s.body}, true
	case "toc":
		return tmpl.Value{Kind: tmpl.Frag, B: s.toc}, true
	case "tags":
		return tagList(p.Tags), true
	}
	return s.site.get(name)
}

type navItem struct{ p *Facts }

func (n navItem) Get(name string) (tmpl.Value, bool) {
	p := n.p
	switch name {
	case "title":
		return tmpl.Value{Kind: tmpl.Str, B: p.Title}, true
	case "url":
		return tmpl.Value{Kind: tmpl.Str, B: []byte(p.URL)}, true
	case "depth":
		return tmpl.Value{Kind: tmpl.Str, B: strconv.AppendInt(nil, int64(len(p.Dirs)), 10)}, true
	case "weight":
		return tmpl.Value{Kind: tmpl.Str, B: strconv.AppendInt(nil, int64(p.Weight), 10)}, true
	case "tags":
		return tagList(p.Tags), true
	}
	return tmpl.Value{}, false
}

type navScope struct {
	site  *siteScope
	pages []tmpl.Scope
}

func newNavScope(site *siteScope, pages []*Facts) *navScope {
	l := make([]tmpl.Scope, len(pages))
	for i, p := range pages {
		l[i] = navItem{p}
	}
	return &navScope{site: site, pages: l}
}

func (s *navScope) Get(name string) (tmpl.Value, bool) {
	switch name {
	case "root":
		return tmpl.Value{Kind: tmpl.Str}, true
	case "pages":
		return tmpl.Value{Kind: tmpl.List, List: s.pages}, true
	}
	return s.site.get(name)
}
