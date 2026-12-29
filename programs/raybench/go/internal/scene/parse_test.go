package scene

import (
	"errors"
	"math"
	"strconv"
	"strings"
	"testing"
)

func TestParseNumber(t *testing.T) {
	good := map[string]float64{
		"0": 0, "1": 1, "-2.5": -2.5, "0.1": 0.1, "1000000": 1e6, "-1000000.0": -1e6,
		"123456.789": 123456.789, "0.000000001": 1e-9, "999999.999999999": 999999.999999999,
	}
	for s, want := range good {
		v, ok := ParseNumber(s)
		if !ok || math.Float64bits(v) != math.Float64bits(want) {
			t.Errorf("ParseNumber(%q) = %v, %v; want %v", s, v, ok, want)
		}
	}
	if v, ok := ParseNumber("-0"); !ok || !math.Signbit(v) {
		t.Errorf("-0 should be -0.0")
	}
	// 0.3 is 3/10 (rounded once), equal to the literal 0.3.
	if v, _ := ParseNumber("0.3"); v != 3.0/10.0 {
		t.Errorf("0.3 mismatch")
	}
	for _, s := range []string{"", "-", "+1", ".5", "1.", "1e3", "nan", "inf", "1,0", "--1",
		"1000000.000000001", "1000001", "1234567890123456", "0.1234567890", "1.2.3", " 1"} {
		if _, ok := ParseNumber(s); ok {
			t.Errorf("ParseNumber(%q) should fail", s)
		}
	}
	if _, ok := ParseNumber("1000000.5"); ok {
		t.Errorf("value above 1e6 must fail")
	}
	if _, ok := ParseNumber("12345.1234567890"); ok {
		t.Errorf("16 digits must fail")
	}
}

func TestParseInt(t *testing.T) {
	if v, ok := ParseInt("255", 0, 255); !ok || v != 255 {
		t.Error("255")
	}
	if v, ok := ParseInt("-0", 0, 255); !ok || v != 0 {
		t.Error("-0")
	}
	for _, s := range []string{"256", "-1", "", "+1", "1.0", "12345678901", "0x1"} {
		if _, ok := ParseInt(s, 0, 255); ok {
			t.Errorf("ParseInt(%q) should fail", s)
		}
	}
	if _, ok := ParseInt("0000000001", 1, 4096); !ok {
		t.Error("10 digits with leading zeros is allowed")
	}
}

func TestValidName(t *testing.T) {
	for _, s := range []string{"a", "_", "A_9", strings.Repeat("x", 64)} {
		if !ValidName(s) {
			t.Errorf("%q should be valid", s)
		}
	}
	for _, s := range []string{"", "9a", "a-b", strings.Repeat("x", 65), "é"} {
		if ValidName(s) {
			t.Errorf("%q should be invalid", s)
		}
	}
}

const head = "raybench 1\nsize 4 3\ncamera 0 0 0 0 0 -1 0 1 0 90\n"

func lineOf(t *testing.T, src string) int {
	t.Helper()
	_, err := Parse([]byte(src), "s.ray", noFiles)
	if err == nil {
		return -1
	}
	return err.(*ParseError).Line
}

func TestParseErrors(t *testing.T) {
	cases := []struct {
		src  string
		line int
	}{
		{"", 0},
		{"# only a comment\n", 0},
		{"raybench 1\n", 0},
		{"raybench 1\nsize 1 1\n", 0},
		{"raybench 2\n", 1},
		{"\n\nraybench 1 1\n", 3},
		{"size 1 1\n", 1},
		{"raybench 1\r\n", 1},
		{"raybench 1\n# x\r\n", 2},
		{"raybench 1\n#\xff\x01 ok\n\xffsize 1 1\n", 3},
		{"raybench 1\nsize 1 1\x7f\n", 2},
		{"raybench 1\n" + strings.Repeat(" ", 4097) + "\n", 2},
		{head + "size 1 1\n", 4},
		{head + "camera 0 0 0 0 0 -1 0 1 0 90\n", 4},
		{head + "raybench 1\n", 4},
		{head + "frob\n", 4},
		{head + "material m glossy 1 1 1\n", 4},
		{head + "material m flat 1 1\n", 4},
		{head + "material m flat 1 1 1\nmaterial m flat 1 1 1\n", 5},
		{head + "sphere m 0 0 0 1\n", 4},
		{head + "material m flat 1 1 1\nsphere m 0 0 0 0\n", 5},
		{head + "material m flat 1 1 1\nsphere m 0 0 0 -0\n", 5},
		{head + "material m flat 1 1 1\nsphere m 0 0 # 1\n", 5},
		{head + "background 0 0 256\n", 4},
		{"raybench 1\ncamera 0 0 0 0 0 -1 0 1 0 180\n", 2},
		{"raybench 1\ncamera 0 0 0 0 0 -1 0 1 0 0\n", 2},
		{"raybench 1\ncamera 1 1 1 1 1 1 0 1 0 90\n", 2},
		{"raybench 1\ncamera 0 0 5 0 0 0 0 0 -3 90\n", 2},
		{"raybench 1\nsize 0 1\n", 2},
		{"raybench 1\nsize 4097 1\n", 2},
	}
	for _, c := range cases {
		if got := lineOf(t, c.src); got != c.line {
			t.Errorf("%q: line %d, want %d", c.src, got, c.line)
		}
	}
}

func TestParseOK(t *testing.T) {
	src := "\n# hi\nraybench\t1\n size 4 3\ncamera 0 0 0 0 0 -1 0 1 0 90\nbackground 1 2 3\nbackground 4 5 6\n" +
		"material a flat 10 20 30\nmaterial b flat 0 0 0\nsphere b 0 0 -3 1\nsphere a 1 2 3 0.5"
	sc, err := Parse([]byte(src), "s.ray", noFiles)
	if err != nil {
		t.Fatal(err)
	}
	if sc.Width != 4 || sc.Height != 3 || sc.Background != [3]uint8{4, 5, 6} {
		t.Errorf("bad header fields %+v", sc)
	}
	if len(sc.Prims) != 2 || sc.Prims[0].Mat != 1 || sc.Prims[1].Radius != 0.5 {
		t.Errorf("bad spheres %+v", sc.Prims)
	}
	if sc.Materials[0].Color != [3]uint8{10, 20, 30} {
		t.Errorf("bad material")
	}
}

func TestTooManyMaterials(t *testing.T) {
	var b strings.Builder
	b.WriteString(head)
	for i := 0; i < 1001; i++ {
		b.WriteString("material m")
		b.WriteString(strconv.Itoa(i))
		b.WriteString(" flat 0 0 0\n")
	}
	if got := lineOf(t, b.String()); got != 3+1001 {
		t.Errorf("line %d", got)
	}
}

func TestFileTooLarge(t *testing.T) {
	data := make([]byte, MaxFile+1)
	for i := range data {
		data[i] = '\n'
	}
	if _, err := Parse(data, "big", noFiles); err == nil || err.(*ParseError).Line != 0 {
		t.Errorf("want line 0, got %v", err)
	}
}

func noFiles(string) ([]byte, error) { return nil, errors.New("no files") }

func TestMeshAndTriangle(t *testing.T) {
	files := map[string]string{
		"dir/a.obj":   "v 0 0 0\nv 1 0 0\nv 0 1 0\nvt 0 0\nf 1 2 3\nf 1/1 2/1 3/1\n",
		"/abs.obj":    "v 0 0 0\n# c\nf 1 1 1\n",
		"dir/bad.obj": "v 0 0 0\nf 1 2 1\n",
	}
	read := func(p string) ([]byte, error) {
		if s, ok := files[p]; ok {
			return []byte(s), nil
		}
		return nil, errors.New("missing")
	}
	src := head + "material m flat 1 2 3\nsphere m 0 0 0 1\ntriangle m 0 0 0 1 0 0 0 1 0\nmesh m a.obj\nmesh m /abs.obj\n"
	sc, err := Parse([]byte(src), "dir/s.ray", read)
	if err != nil {
		t.Fatal(err)
	}
	if len(sc.Prims) != 5 || sc.Prims[1].Kind != KindTriangle || sc.Prims[3].UV != 0 || sc.Prims[2].UV != -1 {
		t.Errorf("prims %+v", sc.Prims)
	}
	_, err = Parse([]byte(head+"material m flat 1 2 3\nmesh m bad.obj\n"), "dir/s.ray", read)
	if pe, ok := err.(*ParseError); !ok || pe.Path != "dir/bad.obj" || pe.Line != 2 {
		t.Errorf("bad obj: %v", err)
	}
	_, err = Parse([]byte(head+"material m flat 1 2 3\nmesh m nope.obj\n"), "dir/s.ray", read)
	if ie, ok := err.(*IoError); !ok || ie.Path != "dir/nope.obj" {
		t.Errorf("missing obj: %v", err)
	}
	if ScenePrefix("s.ray") != "" || ScenePrefix("a/b/s.ray") != "a/b/" {
		t.Error("prefix")
	}
}

func TestParseRef(t *testing.T) {
	good := map[string][2]int64{"1": {1, -1}, "12/3": {12, 3}, "9999999999": {9999999999, -1}}
	for s, w := range good {
		v, vt, ok := parseRef([]byte(s))
		if !ok || v != w[0] || vt != w[1] {
			t.Errorf("%q", s)
		}
	}
	for _, s := range []string{"", "-1", "1/", "1//2", "1/2/3", "/1", "12345678901", "1a"} {
		if _, _, ok := parseRef([]byte(s)); ok {
			t.Errorf("%q should fail", s)
		}
	}
}

func TestParseTexture(t *testing.T) {
	px := func(w, h int) string { return strings.Repeat("\x01\x02\x03", w*h) }
	good := []string{"P6\n2 1\n255\n" + px(2, 1), "P6\n4096 1\n255\n" + px(4096, 1)}
	for _, s := range good {
		if _, err := ParseTexture([]byte(s), "t.ppm"); err != nil {
			t.Errorf("%q: %v", s[:12], err)
		}
	}
	bad := map[string]string{
		"P3\n1 1\n255\n\x01\x02\x03":      "bad texture header",
		"P6\n01 1\n255\n\x01\x02\x03":     "bad texture header",
		"P6\n0 1\n255\n":                  "bad texture header",
		"P6\n1  1\n255\n\x01\x02\x03":     "bad texture header",
		"P6\n# c\n1 1\n255\n\x01\x02\x03": "bad texture header",
		"P6\n1 1\n65535\n\x01\x02\x03":    "bad texture header",
		"P6\n10000 1\n255\n":              "bad texture header",
		"P6\n4097 1\n255\n":               "bad texture size",
		"P6\n1 1\n255\n\x01\x02":          "bad texture size",
		"P6\n1 1\n255\n\x01\x02\x03\x04":  "bad texture size",
		"P6\n1 1\n255":                    "bad texture header",
	}
	for s, msg := range bad {
		_, err := ParseTexture([]byte(s), "t.ppm")
		if err == nil || err.Msg != msg || err.Line != 0 || err.Path != "t.ppm" {
			t.Errorf("%q: got %v, want %s", s, err, msg)
		}
	}
}

func TestLightLimitBeforeIntensity(t *testing.T) {
	src := "raybench 1\nsize 1 1\ncamera 0 0 5 0 0 0 0 1 0 40\n" +
		strings.Repeat("light 0 0 0 1 1 1\n", 64) + "light 0 0 0 -1 1 1\n"
	_, err := Parse([]byte(src), "s.ray", nil)
	var pe *ParseError
	if !errors.As(err, &pe) || pe.Line != 68 || pe.Msg != "too many lights" {
		t.Errorf("got %v", err)
	}
}
