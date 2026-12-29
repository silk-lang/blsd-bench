package site

import (
	"bytes"
	"strings"

	"siteb/internal/diag"
	"siteb/internal/page"
)

// relativeURL is the URL of target relative to a page in directories from.
func relativeURL(from []string, target *Facts) []byte {
	k := 0
	for k < len(from) && k < len(target.Dirs) && from[k] == target.Dirs[k] {
		k++
	}
	var b []byte
	for i := k; i < len(from); i++ {
		b = append(b, "../"...)
	}
	for i := k; i < len(target.Dirs); i++ {
		b = append(b, target.Dirs[i]...)
		b = append(b, '/')
	}
	segs := strings.Split(target.URL, "/")
	return append(b, segs[len(segs)-1]...)
}

// resolveLinks resolves every link of a published page against the
// published pages (by path). It returns the number of internal links
// resolved and, when render is set, the per-link renderings.
func resolveLinks(p *Facts, published map[string]*Facts, render bool) ([]page.Resolved, int, *diag.Error) {
	var res []page.Resolved
	if render {
		res = make([]page.Resolved, len(p.Links))
	}
	count := 0
	var segs []string
	var key []byte
	for i := range p.Links {
		l := &p.Links[i]
		dest := l.Dest
		if !l.Xref {
			if bytes.Contains(dest, []byte("://")) || bytes.HasPrefix(dest, []byte("mailto:")) {
				if render {
					res[i].Href = dest
				}
				continue
			}
			if len(dest) > 0 && dest[0] == '#' {
				if _, ok := p.Anchors[string(dest[1:])]; !ok {
					return nil, 0, diag.New(diag.BrokenAnchor, p.Path, l.Off)
				}
				if render {
					res[i].Href = dest
				}
				count++
				continue
			}
		}
		path, frag, hasFrag := dest, []byte(nil), false
		if h := bytes.IndexByte(dest, '#'); h >= 0 {
			path, frag, hasFrag = dest[:h], dest[h+1:], true
		}
		if !bytes.HasSuffix(path, []byte(".md")) {
			if l.Xref {
				return nil, 0, diag.New(diag.BrokenLink, p.Path, l.Off)
			}
			if render {
				res[i].Href = dest
			}
			continue
		}
		segs = segs[:0]
		if path[0] != '/' {
			segs = append(segs, p.Dirs...)
		}
		bad := false
		for _, s := range bytes.Split(bytes.TrimLeft(path, "/"), []byte("/")) {
			switch string(s) {
			case "", ".":
			case "..":
				if len(segs) == 0 {
					bad = true
				} else {
					segs = segs[:len(segs)-1]
				}
			default:
				segs = append(segs, string(s))
			}
			if bad {
				break
			}
		}
		var target *Facts
		if !bad && len(segs) > 0 {
			key = append(key[:0], "content"...)
			for _, s := range segs {
				key = append(key, '/')
				key = append(key, s...)
			}
			target = published[string(key)]
		}
		if target == nil {
			return nil, 0, diag.New(diag.BrokenLink, p.Path, l.Off)
		}
		if hasFrag {
			if _, ok := target.Anchors[string(frag)]; !ok {
				return nil, 0, diag.New(diag.BrokenAnchor, p.Path, l.Off)
			}
		}
		if render {
			href := relativeURL(p.Dirs, target)
			if hasFrag {
				href = append(append(href, '#'), frag...)
			}
			res[i].Href = href
			if l.Xref {
				res[i].Target = target.Path
			}
		}
		count++
	}
	return res, count, nil
}
