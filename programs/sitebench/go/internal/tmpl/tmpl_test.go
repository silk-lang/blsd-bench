package tmpl

import "testing"

type mapScope map[string]Value

func (m mapScope) Get(n string) (Value, bool) { v, ok := m[n]; return v, ok }

func TestParseRender(t *testing.T) {
	set := Set{}
	for _, c := range [][2]string{
		{"page", "<t>{{ title }}</t>{ } }}{{#if tags}}{{#each tags}}[{{name}}]{{/each}}{{else}}none{{/if}}{{> _p}}"},
		{"_p", "|{{body}}"},
	} {
		tp, d := Parse(c[0], "templates/"+c[0]+".html", []byte(c[1]))
		if d != nil {
			t.Fatal(d)
		}
		set[c[0]] = tp
	}
	if d := set.Check(set["page"], PageScope); d != nil {
		t.Fatal(d)
	}
	sc := mapScope{"title": {Kind: Str, B: []byte("A&B")}, "body": {Kind: Frag, B: []byte("<p>")},
		"tags": {Kind: List, List: []Scope{mapScope{"name": {Kind: Str, B: []byte("x")}}}}}
	got := string(set["page"].Render(nil, sc))
	if got != "<t>A&amp;B</t>{ } }}[x]|<p>" {
		t.Errorf("got %q", got)
	}
}

func TestParseErrors(t *testing.T) {
	cases := map[string]int{
		"ab{{x":                     2,
		"{{#if a}}{{/each}}":        9,
		"{{#if a}}{{else}}{{else}}": 17,
		"x{{#each a}}{{#if b}}":     12,
		"{{ #if a }}{{/if}}":        -1,
		"{{#ifa}}":                  0,
		"{{>}}":                     0,
		"{{> a-b }}":                -1,
		"{{A}}":                     0,
	}
	for src, off := range cases {
		_, d := Parse("t", "t", []byte(src))
		if off < 0 {
			if d != nil {
				t.Errorf("%q: unexpected %v", src, d)
			}
			continue
		}
		if d == nil || d.Offset != off {
			t.Errorf("%q: got %v, want offset %d", src, d, off)
		}
	}
}
