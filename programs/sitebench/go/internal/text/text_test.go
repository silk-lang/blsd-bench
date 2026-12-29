package text

import "testing"

func TestInvalidUTF8(t *testing.T) {
	cases := []struct {
		in   string
		want int
	}{
		{"", -1},
		{"café", -1},
		{"� ok", -1},
		{"ab\xc0\xaf", 2},         // overlong
		{"x\xed\xa0\x80", 1},      // surrogate
		{"\xf4\x90\x80\x80", 0},   // above U+10FFFF
		{"abc\xe2\x82", 3},        // truncated at end
		{"\xf0\x9f\x98\x80z", -1}, // 4-byte
	}
	for _, c := range cases {
		if got := InvalidUTF8([]byte(c.in)); got != c.want {
			t.Errorf("InvalidUTF8(%q) = %d, want %d", c.in, got, c.want)
		}
	}
}

func TestSplitLines(t *testing.T) {
	ls := SplitLines([]byte("a\r\nb\rc\n\nd"))
	want := []struct {
		text string
		off  int
	}{{"a", 0}, {"b\rc", 3}, {"", 7}, {"d", 8}}
	if len(ls) != len(want) {
		t.Fatalf("got %d lines", len(ls))
	}
	for i, w := range want {
		if string(ls[i].Text) != w.text || ls[i].Off() != w.off {
			t.Errorf("line %d = %q@%d, want %q@%d", i, ls[i].Text, ls[i].Off(), w.text, w.off)
		}
	}
	if n := len(SplitLines(nil)); n != 0 {
		t.Errorf("empty input: %d lines", n)
	}
}

func TestEscape(t *testing.T) {
	if got := string(Escape([]byte(`a&b<c>"d'`))); got != `a&amp;b&lt;c&gt;&quot;d'` {
		t.Errorf("Escape = %q", got)
	}
}

func TestSlug(t *testing.T) {
	cases := map[string]string{
		"Hello World":    "hello-world",
		"  -- A -- b --": "a-b",
		"Fish & Chips!":  "fish-chips",
		"café\tbar":      "café-bar",
		"!!!":            "section",
		"":               "section",
		"a_b-c":          "a_b-c",
	}
	for in, want := range cases {
		if got := string(Slug([]byte(in))); got != want {
			t.Errorf("Slug(%q) = %q, want %q", in, got, want)
		}
	}
}

func TestFNV1a64(t *testing.T) {
	for in, want := range map[string]uint64{"": 0xcbf29ce484222325, "a": 0xaf63dc4c8601ec8c, "foobar": 0x85944171f73967e8} {
		if got := FNV1a64([]byte(in)); got != want {
			t.Errorf("FNV1a64(%q) = %x, want %x", in, got, want)
		}
	}
}
