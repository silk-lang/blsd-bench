package page

import (
	"testing"

	"siteb/internal/diag"
	"siteb/internal/text"
)

func anyTemplate(n string) bool { return n == "page" || n == "alt" }

func TestFrontMatterErrors(t *testing.T) {
	cases := []struct {
		src  string
		cat  diag.Category
		off  int
		pass bool
	}{
		{"---\ntitle: X\n---\n", "", 0, true},
		{"---\n\t\ntitle:\tX \nweight: -12\ntags: [a, b-1]\ndraft: true\ntemplate: alt\n---", "", 0, true},
		{"--- \ntitle: X\n---\n", diag.FrontMatter, 0, false},
		{"---\ntitle:X\n---\n", diag.FrontMatter, 4, false},
		{"---\ntitle: X\ntitle: Y\n---\n", diag.FrontMatter, 13, false},
		{"---\ndate: 1\n---\n", diag.FrontMatter, 4, false},
		{"---\n\n---\n", diag.MissingTitle, 5, false},
		{"---\ntitle:  \n---\n", diag.BadValue, 4, false},
		{"---\ntitle: X\nweight: 01\n---\n", diag.BadValue, 13, false},
		{"---\ntitle: X\nweight: -0\n---\n", diag.BadValue, 13, false},
		{"---\ntitle: X\nweight: 1000001\n---\n", diag.BadValue, 13, false},
		{"---\ntitle: X\ntags: [a,a]\n---\n", diag.BadValue, 13, false},
		{"---\ntitle: X\ntemplate: nav\n---\n", diag.BadValue, 13, false},
		{"---\ntitle: X\n", diag.FrontMatter, 13, false},
	}
	for _, c := range cases {
		_, d := ParseFrontMatter(text.SplitLines([]byte(c.src)), "p", len(c.src), anyTemplate)
		if c.pass {
			if d != nil {
				t.Errorf("%q: unexpected %v", c.src, d)
			}
			continue
		}
		if d == nil || d.Category != c.cat || d.Offset != c.off {
			t.Errorf("%q: got %v, want %s %d", c.src, d, c.cat, c.off)
		}
	}
}

func render(t *testing.T, body string) string {
	t.Helper()
	p, d := Parse("content/x.md", []byte("---\ntitle: T\n---\n"+body), anyTemplate)
	if d != nil {
		t.Fatalf("%q: %v", body, d)
	}
	res := make([]Resolved, len(p.Links))
	for i, l := range p.Links {
		res[i] = Resolved{Href: l.Dest, Target: "TT"}
	}
	var slots []Slot
	out := AppendBody(nil, p.Blocks, res, &slots)
	return string(FillBody(nil, out, slots, func(s string) []byte { return []byte(s) }))
}

func TestBodyRender(t *testing.T) {
	cases := map[string]string{
		"# Hi\n## Hi":                     "<h1 id=\"hi\">Hi</h1>\n<h2 id=\"hi-2\">Hi</h2>",
		"a *b* **c** ***d*** \\* `x*` *":  "<p>a <em>b</em> <strong>c</strong> <strong>*d</strong>* * <code>x*</code> *</p>",
		"[l *e*](u.md) [[t.md]] [x](a b)": "<p><a href=\"u.md\">l <em>e</em></a> <a href=\"t.md\">TT</a> [x](a b)</p>",
		"- a\n- b\n\n  c\n\n3. x":         "<ul>\n<li>a</li>\n<li>b\n<p>c</p></li>\n</ul>\n<ol start=\"3\">\n<li>x</li>\n</ol>",
		"> q\n>\n> # h\n\n>":              "<blockquote>\n<p>q</p>\n<h1 id=\"h\">h</h1>\n</blockquote>\n<blockquote></blockquote>",
		"```go x\n<a>\n```` \npara\n- i":  "<pre><code class=\"language-go\">&lt;a&gt;\n</code></pre>\n<p>para</p>\n<ul>\n<li>i</li>\n</ul>",
	}
	for in, want := range cases {
		if got := render(t, in); got != want {
			t.Errorf("%q:\n got %q\nwant %q", in, got, want)
		}
	}
}

func TestBodyErrors(t *testing.T) {
	head := "---\ntitle: T\n---\n"
	cases := []struct {
		body string
		cat  diag.Category
		off  int
	}{
		{"x\n```\ny", diag.UnclosedFence, 2},
		{">>>>>>>> ok\n", "", 0},
		{"a\n>>>>>>>>>", diag.TooDeep, 10},
		{"- - - - - - - - x", "", 0},
		{"- - - - - - - - - x", diag.TooDeep, 16},
	}
	for _, c := range cases {
		_, d := Parse("content/p.md", []byte(head+c.body), anyTemplate)
		if c.cat == "" {
			if d != nil {
				t.Errorf("%q: unexpected %v", c.body, d)
			}
			continue
		}
		if d == nil || d.Category != c.cat || d.Offset != len(head)+c.off {
			t.Errorf("%q: got %v, want %s %d", c.body, d, c.cat, len(head)+c.off)
		}
	}
}

func TestFacts(t *testing.T) {
	src := "---\ntitle: T\n---\n## A b\n\nWord word `code` [x](#a-b)\n- ### A b\n  [[y.md]]\n"
	p, d := Parse("content/d/x.md", []byte(src), anyTemplate)
	if d != nil {
		t.Fatal(d)
	}
	if p.URL != "d/x.html" || len(p.Dirs) != 1 || len(p.TOC) != 2 || string(p.TOC[1].Slug) != "a-b-2" {
		t.Errorf("url %q dirs %v toc %+v", p.URL, p.Dirs, p.TOC)
	}
	if len(p.Links) != 2 || p.Links[0].Off != 42 || !p.Links[1].Xref || p.Links[1].Off != 64 {
		t.Errorf("links %+v", p.Links)
	}
	got := map[string]int{}
	for _, tc := range p.Terms {
		got[tc.Term] = tc.Count
	}
	if got["word"] != 2 || len(got) != 1 {
		t.Errorf("terms %v", got)
	}
}
