package site

import (
	"bytes"
	"os"
	"path/filepath"
	"slices"
	"strconv"
	"strings"

	"siteb/internal/conf"
	"siteb/internal/diag"
	"siteb/internal/page"
	"siteb/internal/text"
	"siteb/internal/tmpl"
)

// Options configure a build.
type Options struct {
	Src         string
	Out         string
	Cache       string
	Incremental bool   // read the cache (spec m3)
	StatsPath   string // empty: no stats file
}

var reserved = map[string]bool{"nav.html": true, "search.json": true, "sitemap.xml": true}

// lstatKind returns the file type bits of path (0 for a regular file), or
// os.ModeIrregular when it does not exist.
func lstatKind(path string) os.FileMode {
	fi, err := os.Lstat(path)
	if err != nil {
		return os.ModeIrregular
	}
	return fi.Mode().Type()
}

func isRegular(path string) bool { return lstatKind(path) == 0 }

// readCounted reads an input file and counts it.
func readCounted(src, rel string, st *Stats) ([]byte, *diag.Error) {
	data, err := os.ReadFile(filepath.Join(src, rel))
	if err != nil {
		return nil, diag.New(diag.IO, rel, 0)
	}
	st.FilesDiscovered++
	st.BytesRead += len(data)
	return data, nil
}

func readInput(src, rel string, st *Stats) ([]byte, *diag.Error) {
	data, d := readCounted(src, rel, st)
	if d != nil {
		return nil, d
	}
	if off := text.InvalidUTF8(data); off >= 0 {
		return nil, diag.New(diag.BadUTF8, rel, off)
	}
	return data, nil
}

// checkInputs reports the first missing required input.
func checkInputs(src string) *diag.Error {
	if lstatKind(filepath.Join(src, conf.Path)) != 0 {
		return diag.New(diag.MissingInput, conf.Path, 0)
	}
	if lstatKind(filepath.Join(src, "content")) != os.ModeDir {
		return diag.New(diag.MissingInput, "content", 0)
	}
	for _, t := range []string{"templates/page.html", "templates/nav.html"} {
		if lstatKind(filepath.Join(src, t)) != 0 {
			return diag.New(diag.MissingInput, t, 0)
		}
	}
	return nil
}

// templates is the loaded template set with each file's hash.
type templates struct {
	set   tmpl.Set
	hash  map[string]uint64
	names []string // sorted
}

// loadTemplates parses every template (file name order), then checks the
// non-partial ones (name order).
func loadTemplates(src string, st *Stats) (*templates, *diag.Error) {
	files, d := templateFiles(src)
	if d != nil {
		return nil, d
	}
	ts := &templates{set: tmpl.Set{}, hash: map[string]uint64{}}
	for _, f := range files {
		rel := "templates/" + f
		name := f[:len(f)-len(".html")]
		if !isName(name) {
			return nil, diag.New(diag.BadPath, rel, 0)
		}
		data, d := readInput(src, rel, st)
		if d != nil {
			return nil, d
		}
		t, d := tmpl.Parse(name, rel, data)
		if d != nil {
			return nil, d
		}
		ts.set[name] = t
		ts.hash[name] = text.FNV1a64(data)
		ts.names = append(ts.names, name)
	}
	slices.Sort(ts.names)
	for _, n := range ts.names {
		t := ts.set[n]
		if t.IsPartial() {
			continue
		}
		scope := tmpl.PageScope
		if n == "nav" {
			scope = tmpl.NavScope
		}
		if d := ts.set.Check(t, scope); d != nil {
			return nil, d
		}
	}
	return ts, nil
}

// closureChanged reports whether the closure of template name (itself and
// every template reachable through includes, in any branch) contains a
// template in changed.
func closureChanged(set tmpl.Set, name string, changed map[string]bool) bool {
	seen := map[string]bool{}
	todo := []string{name}
	var stack []*tmpl.Node
	for len(todo) > 0 {
		n := todo[len(todo)-1]
		todo = todo[:len(todo)-1]
		t, ok := set[n]
		if seen[n] || !ok {
			continue
		}
		if changed[n] {
			return true
		}
		seen[n] = true
		push := func(nodes []tmpl.Node) {
			for i := range nodes {
				stack = append(stack, &nodes[i])
			}
		}
		push(t.Nodes)
		for len(stack) > 0 {
			nd := stack[len(stack)-1]
			stack = stack[:len(stack)-1]
			switch nd.Kind {
			case tmpl.Include:
				todo = append(todo, nd.Name)
			case tmpl.If:
				push(nd.Then)
				push(nd.Else)
			case tmpl.Each:
				push(nd.Then)
			}
		}
	}
	return false
}

// termsDiff adds to changed every term whose count differs between o and n.
func termsDiff(o, n []page.TermCount, changed map[string]struct{}) {
	m := make(map[string]int, len(o))
	for _, tc := range o {
		m[tc.Term] = tc.Count
	}
	for _, tc := range n {
		if c, ok := m[tc.Term]; !ok || c != tc.Count {
			changed[tc.Term] = struct{}{}
		}
		delete(m, tc.Term)
	}
	for t := range m {
		changed[t] = struct{}{}
	}
}

// Build runs a full, recovery or incremental build (spec m3). Every input
// check happens before the first write; the cache is written last.
func Build(o *Options) (*Stats, *diag.Error) {
	st := &Stats{}
	// Phase 1: configuration, templates and the old cache.
	if d := checkInputs(o.Src); d != nil {
		return nil, d
	}
	var old *cacheData
	if o.Incremental {
		old = loadCache(o.Cache, o.Out)
	}
	if old != nil {
		st.CacheUsed = 1
	}
	cdata, d := readCounted(o.Src, conf.Path, st)
	if d != nil {
		return nil, d
	}
	cfg, d := conf.Parse(cdata)
	if d != nil {
		return nil, d
	}
	confHash := text.FNV1a64(cdata)
	ts, d := loadTemplates(o.Src, st)
	if d != nil {
		return nil, d
	}
	tpls := ts.set
	isPageTemplate := func(n string) bool {
		t, ok := tpls[n]
		return ok && n != "nav" && !t.IsPartial()
	}

	// Phase 2: per page: read and hash; reuse the cached facts of an
	// unchanged page, otherwise validate, parse and derive facts.
	paths, d := Discover(o.Src)
	if d != nil {
		return nil, d
	}
	facts := make([]*Facts, 0, len(paths))
	for _, rel := range paths {
		if !ValidPagePath(rel) {
			return nil, diag.New(diag.BadPath, rel, 0)
		}
		data, d := readCounted(o.Src, rel, st)
		if d != nil {
			return nil, d
		}
		h := text.FNV1a64(data)
		if old != nil {
			if c := old.pages[rel]; c != nil && c.Hash == h {
				if c.TemplateOff >= 0 && !isPageTemplate(c.Template) {
					return nil, diag.New(diag.BadValue, rel, c.TemplateOff)
				}
				facts = append(facts, c)
				continue
			}
		}
		if off := text.InvalidUTF8(data); off >= 0 {
			return nil, diag.New(diag.BadUTF8, rel, off)
		}
		p, d := page.Parse(rel, data, isPageTemplate)
		if d != nil {
			return nil, d
		}
		st.PagesParsed++
		facts = append(facts, factsFromPage(p, h))
	}

	// Phase 3: global checks and link resolution from the facts.
	var published []*Facts // path order
	byPath := map[string]*Facts{}
	for _, f := range facts {
		if !f.Draft {
			published = append(published, f)
			byPath[f.Path] = f
		}
	}
	for _, f := range published {
		if reserved[f.URL] {
			return nil, diag.New(diag.OutputCollision, f.Path, 0)
		}
	}
	resolved := make([][]page.Resolved, len(published))
	for i, f := range published {
		res, n, d := resolveLinks(f, byPath, f.reparsed)
		if d != nil {
			return nil, d
		}
		resolved[i] = res
		st.LinksResolved += n
	}

	// Phase 4: decide what to render (spec m3 section 5), render, write.
	changedTpl := map[string]bool{}
	titleChanged := map[string]bool{}
	confChanged := true
	if old != nil {
		for n, h := range ts.hash {
			if oh, ok := old.templates[n]; !ok || oh != h {
				changedTpl[n] = true
			}
		}
		for n := range old.templates {
			if _, ok := ts.hash[n]; !ok {
				changedTpl[n] = true
			}
		}
		confChanged = old.confHash != confHash
		for _, f := range published {
			if c := old.pages[f.Path]; c != nil && !c.Draft && !bytes.Equal(c.Title, f.Title) {
				titleChanged[f.Path] = true
			}
		}
	}
	closureMemo := map[string]bool{}
	// unchanged reports whether a rendered output equal to hash h is
	// already in place.
	unchanged := func(path string, h uint64, fileOK bool) bool {
		if old == nil || !fileOK {
			return false
		}
		oh, ok := old.outputs[path]
		return ok && oh == h
	}

	if err := os.MkdirAll(o.Out, 0o777); err != nil {
		return nil, diag.New(diag.IO, o.Out, 0)
	}
	w := newWriter(o.Out)
	outputs := make([]output, 0, len(published)+len(reserved))
	site := siteScope{title: cfg.Title, baseURL: cfg.BaseURL}
	titleOf := func(path string) []byte { return byPath[path].Title }
	var body, html []byte
	for i, f := range published {
		if f.reparsed {
			f.Body = page.AppendBody(nil, f.pg.Blocks, resolved[i], &f.Slots)
			f.HasBody = true
			f.pg = nil
		}
		need := old == nil || f.reparsed || confChanged
		if !need {
			c, ok := closureMemo[f.Template]
			if !ok {
				c = closureChanged(tpls, f.Template, changedTpl)
				closureMemo[f.Template] = c
			}
			need = c
		}
		if !need && len(titleChanged) > 0 {
			for _, s := range f.Slots {
				if titleChanged[s.Target] {
					need = true
					break
				}
			}
		}
		fileOK := old == nil || isRegular(filepath.Join(o.Out, f.URL))
		if !need && fileOK {
			outputs = append(outputs, output{f.URL, old.outputs[f.URL]})
			continue
		}
		body = page.FillBody(body[:0], f.Body, f.Slots, titleOf)
		sc := &pageScope{site: &site, p: f, body: body, toc: f.TOC}
		html = tpls[f.Template].Render(html[:0], sc)
		st.PagesRendered++
		h := text.FNV1a64(html)
		if !unchanged(f.URL, h, fileOK) {
			if d := w.write(f.URL, html); d != nil {
				return nil, d
			}
		}
		outputs = append(outputs, output{f.URL, h})
	}

	// Global outputs, always recomputed from the facts.
	byURL := slices.Clone(published)
	slices.SortFunc(byURL, func(a, b *Facts) int { return strings.Compare(a.URL, b.URL) })
	nav := slices.Clone(published)
	slices.SortFunc(nav, func(a, b *Facts) int {
		if a.Weight != b.Weight {
			return a.Weight - b.Weight
		}
		return strings.Compare(a.URL, b.URL)
	})
	globals := []struct {
		name string
		data []byte
	}{
		{"nav.html", tpls["nav"].Render(nil, newNavScope(&site, nav))},
		{"search.json", searchJSON(byURL, st)},
		{"sitemap.xml", sitemapXML(cfg.BaseURL, byURL)},
	}
	for _, g := range globals {
		h := text.FNV1a64(g.data)
		fileOK := old == nil || isRegular(filepath.Join(o.Out, g.name))
		if !unchanged(g.name, h, fileOK) {
			if d := w.write(g.name, g.data); d != nil {
				return nil, d
			}
		}
		outputs = append(outputs, output{g.name, h})
	}
	st.OutputsWritten = w.written

	// Terms whose count changed for some page (spec m3 section 6).
	if old == nil {
		st.TermsChanged = st.IndexTerms
	} else {
		changed := map[string]struct{}{}
		for _, f := range published {
			if f.reparsed {
				var ot []page.TermCount
				if c := old.pages[f.Path]; c != nil && !c.Draft {
					ot = c.Terms
				}
				termsDiff(ot, f.Terms, changed)
			}
		}
		for path, c := range old.pages {
			if _, ok := byPath[path]; !ok && !c.Draft {
				termsDiff(c.Terms, nil, changed)
			}
		}
		st.TermsChanged = len(changed)
	}

	// Delete stale managed outputs (ascending path order), then save the
	// cache.
	if old != nil {
		managed := make(map[string]struct{}, len(outputs))
		for _, out := range outputs {
			managed[out.path] = struct{}{}
		}
		var stale []string
		for _, p := range old.outOrder {
			if _, ok := managed[p]; !ok {
				stale = append(stale, p)
			}
		}
		slices.Sort(stale)
		for _, p := range stale {
			dest := filepath.Join(o.Out, p)
			if isRegular(dest) {
				if err := os.Remove(dest); err != nil {
					return nil, diag.New(diag.IO, dest, 0)
				}
				st.OutputsDeleted++
			}
		}
	}
	if d := saveCache(o.Cache, o.Out, confHash, ts.names, ts.hash, facts, outputs); d != nil {
		return nil, d
	}
	st.CacheBytes = dirSize(o.Cache)
	if o.StatsPath != "" {
		if err := os.WriteFile(o.StatsPath, st.Format(), 0o666); err != nil {
			return nil, diag.New(diag.IO, o.StatsPath, 0)
		}
	}
	return st, nil
}

// writer writes output files, creating each directory once.
type writer struct {
	out     string
	dirs    map[string]bool
	written int
}

func newWriter(out string) *writer { return &writer{out: out, dirs: map[string]bool{}} }

func (w *writer) write(rel string, data []byte) *diag.Error {
	dest := filepath.Join(w.out, rel)
	if dir := filepath.Dir(dest); !w.dirs[dir] {
		if err := os.MkdirAll(dir, 0o777); err != nil {
			return diag.New(diag.IO, dest, 0)
		}
		w.dirs[dir] = true
	}
	if err := os.WriteFile(dest, data, 0o666); err != nil {
		return diag.New(diag.IO, dest, 0)
	}
	w.written++
	return nil
}

// searchJSON builds search.json from the pages' term facts (pages sorted
// by URL; position = page number).
func searchJSON(byURL []*Facts, st *Stats) []byte {
	type posting struct{ page, count int }
	postings := map[string][]posting{}
	for i, p := range byURL {
		for _, tc := range p.Terms {
			postings[tc.Term] = append(postings[tc.Term], posting{i, tc.Count})
		}
	}
	terms := make([]string, 0, len(postings))
	for t := range postings {
		terms = append(terms, t)
	}
	slices.Sort(terms)
	st.IndexTerms = len(terms)
	b := []byte("{\"pages\":[\n")
	for i, p := range byURL {
		if i > 0 {
			b = append(b, ",\n"...)
		}
		b = append(b, `{"url":`...)
		b = text.AppendJSONString(b, []byte(p.URL))
		b = append(b, `,"title":`...)
		b = text.AppendJSONString(b, p.Title)
		b = append(b, '}')
	}
	b = append(b, "\n],\"terms\":[\n"...)
	for i, t := range terms {
		if i > 0 {
			b = append(b, ",\n"...)
		}
		b = append(b, '[')
		b = text.AppendJSONString(b, []byte(t))
		b = append(b, ",["...)
		for k, pc := range postings[t] {
			if k > 0 {
				b = append(b, ',')
			}
			b = append(b, '[')
			b = strconv.AppendInt(b, int64(pc.page), 10)
			b = append(b, ',')
			b = strconv.AppendInt(b, int64(pc.count), 10)
			b = append(b, ']')
		}
		b = append(b, "]]"...)
	}
	return append(b, "\n]}\n"...)
}

func sitemapXML(baseURL []byte, byURL []*Facts) []byte {
	b := []byte("<?xml version=\"1.0\" encoding=\"UTF-8\"?>\n<urlset xmlns=\"http://www.sitemaps.org/schemas/sitemap/0.9\">\n")
	var loc []byte
	for _, p := range byURL {
		loc = append(append(loc[:0], baseURL...), p.URL...)
		b = append(b, "<url><loc>"...)
		b = text.AppendXMLEscaped(b, loc)
		b = append(b, "</loc></url>\n"...)
	}
	return append(b, "</urlset>\n"...)
}
