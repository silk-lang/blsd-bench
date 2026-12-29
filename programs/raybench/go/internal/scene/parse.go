package scene

import (
	"raybench/internal/vec"
)

var pow10 = [10]float64{1e0, 1e1, 1e2, 1e3, 1e4, 1e5, 1e6, 1e7, 1e8, 1e9}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// ParseNumber implements the spec's Number rule: -?[0-9]+(\.[0-9]+)?, at most
// 15 digits in total and 9 after the point, value double(m)/double(10^k),
// |v| <= 1000000.
func ParseNumber(tok string) (float64, bool) { return parseNumber(tok) }

type bytesOrString interface{ ~string | ~[]byte }

func parseNumber[T bytesOrString](tok T) (float64, bool) {
	i := 0
	neg := false
	if i < len(tok) && tok[i] == '-' {
		neg = true
		i++
	}
	start := i
	for i < len(tok) && isDigit(tok[i]) {
		i++
	}
	intDigits := i - start
	if intDigits == 0 {
		return 0, false
	}
	fracDigits := 0
	if i < len(tok) && tok[i] == '.' {
		i++
		fs := i
		for i < len(tok) && isDigit(tok[i]) {
			i++
		}
		fracDigits = i - fs
		if fracDigits == 0 {
			return 0, false
		}
	}
	if i != len(tok) {
		return 0, false
	}
	if intDigits+fracDigits > 15 || fracDigits > 9 {
		return 0, false
	}
	var m int64
	for j := start; j < len(tok); j++ {
		if tok[j] == '.' {
			continue
		}
		m = m*10 + int64(tok[j]-'0')
	}
	v := float64(m) / pow10[fracDigits]
	if neg {
		v = -v
	}
	if v > MaxCoord || v < -MaxCoord {
		return 0, false
	}
	return v, true
}

// ParseInt implements the spec's Integer rule -?[0-9]{1,10}, range lo..hi.
func ParseInt(tok string, lo, hi int64) (int64, bool) {
	i := 0
	neg := false
	if i < len(tok) && tok[i] == '-' {
		neg = true
		i++
	}
	n := len(tok) - i
	if n < 1 || n > 10 {
		return 0, false
	}
	var v int64
	for ; i < len(tok); i++ {
		if !isDigit(tok[i]) {
			return 0, false
		}
		v = v*10 + int64(tok[i]-'0')
	}
	if neg {
		v = -v
	}
	if v < lo || v > hi {
		return 0, false
	}
	return v, true
}

// ValidName implements [A-Za-z_][A-Za-z0-9_]{0,63}.
func ValidName(s string) bool {
	if len(s) < 1 || len(s) > 64 {
		return false
	}
	for i := 0; i < len(s); i++ {
		c := s[i]
		alpha := (c >= 'A' && c <= 'Z') || (c >= 'a' && c <= 'z') || c == '_'
		if !alpha && !(i > 0 && isDigit(c)) {
			return false
		}
	}
	return true
}

// tokenize splits on spaces and tabs into toks (reused) and returns it.
func tokenize(line []byte, toks [][]byte) [][]byte {
	toks = toks[:0]
	i := 0
	for i < len(line) {
		for i < len(line) && (line[i] == ' ' || line[i] == '\t') {
			i++
		}
		s := i
		for i < len(line) && line[i] != ' ' && line[i] != '\t' {
			i++
		}
		if i > s {
			toks = append(toks, line[s:i])
		}
	}
	return toks
}

// forEachLine applies the shared line rules of spec/m1.md (also used for
// OBJ files) and calls fn with the 1-based line number and the tokens of
// every directive line. The token slice is reused between calls.
func forEachLine(data []byte, path string, fn func(no int, toks [][]byte) *ParseError) *ParseError {
	if len(data) > MaxFile {
		return &ParseError{path, 0, "file too large"}
	}
	var toks [][]byte
	no := 0
	pos := 0
	for pos < len(data) {
		end := pos
		for end < len(data) && data[end] != '\n' {
			end++
		}
		raw := data[pos:end]
		pos = end + 1
		no++
		if len(raw) > MaxLine {
			return &ParseError{path, no, "line too long"}
		}
		blank, comment := true, false
		for _, c := range raw {
			if c == '\r' {
				return &ParseError{path, no, "carriage return"}
			}
		}
		for _, c := range raw {
			if c == ' ' || c == '\t' {
				continue
			}
			blank = false
			comment = c == '#'
			break
		}
		if blank || comment {
			continue
		}
		for _, c := range raw {
			if c >= 0x80 || (c < 0x20 && c != '\t') || c == 0x7f {
				return &ParseError{path, no, "invalid byte"}
			}
		}
		toks = tokenize(raw, toks)
		if err := fn(no, toks); err != nil {
			return err
		}
	}
	return nil
}

type parser struct {
	path string
	line int
	// ReadFile reads a mesh's OBJ file (nil error) or reports it unreadable.
	readFile func(path string) ([]byte, error)
}

func (p *parser) fail(msg string) *ParseError {
	return &ParseError{Path: p.path, Line: p.line, Msg: msg}
}

// IoError reports an unreadable file referenced by the scene (an OBJ).
type IoError struct{ Path string }

func (e *IoError) Error() string { return e.Path + ": cannot read" }

// Parse parses scene bytes; path is used verbatim in errors. readFile reads
// mesh OBJ files (os.ReadFile-like); an error from it becomes an *IoError.
// The returned error is a *ParseError or an *IoError.
func Parse(data []byte, path string, readFile func(string) ([]byte, error)) (*Scene, error) {
	sc := &Scene{MaterialIndex: map[string]int{}}
	p := &parser{path: path, readFile: readFile}
	seenHeader, seenSize, seenCamera := false, false, false
	var ioErr *IoError
	perr := forEachLine(data, path, func(no int, btoks [][]byte) *ParseError {
		p.line = no
		toks := make([]string, len(btoks))
		for i, b := range btoks {
			toks[i] = string(b)
		}
		kw, args := toks[0], toks[1:]
		if !seenHeader {
			if kw != "raybench" || len(args) != 1 || args[0] != "1" {
				return p.fail("expected 'raybench 1' header")
			}
			seenHeader = true
			return nil
		}
		switch kw {
		case "raybench":
			return p.fail("duplicate header")
		case "size":
			if seenSize {
				return p.fail("duplicate size")
			}
			seenSize = true
			return p.size(sc, args)
		case "camera":
			if seenCamera {
				return p.fail("duplicate camera")
			}
			seenCamera = true
			return p.camera(sc, args)
		case "background":
			return p.background(sc, args)
		case "material":
			err, ie := p.material(sc, args)
			if ie != nil {
				ioErr = ie
				return &ParseError{} // stop; replaced by ioErr below
			}
			return err
		case "sphere":
			return p.sphere(sc, args)
		case "triangle":
			return p.triangle(sc, args)
		case "light":
			return p.light(sc, args)
		case "ambient":
			return p.ambient(sc, args)
		case "mesh":
			err, ie := p.mesh(sc, args)
			if ie != nil {
				ioErr = ie
				return &ParseError{} // stop; replaced by ioErr below
			}
			return err
		}
		return p.fail("unknown directive")
	})
	if ioErr != nil {
		return nil, ioErr
	}
	if perr != nil {
		return nil, perr
	}
	if !seenHeader {
		return nil, &ParseError{path, 0, "missing header"}
	}
	if !seenSize {
		return nil, &ParseError{path, 0, "missing size"}
	}
	if !seenCamera {
		return nil, &ParseError{path, 0, "missing camera"}
	}
	return sc, nil
}

func (p *parser) numbers(args []string, n int) ([]float64, *ParseError) {
	if len(args) != n {
		return nil, p.fail("wrong number of fields")
	}
	out := make([]float64, n)
	for i, t := range args {
		v, ok := ParseNumber(t)
		if !ok {
			return nil, p.fail("bad number")
		}
		out[i] = v
	}
	return out, nil
}

func (p *parser) colors(args []string) ([3]uint8, *ParseError) {
	var c [3]uint8
	for i, t := range args {
		v, ok := ParseInt(t, 0, 255)
		if !ok {
			return c, p.fail("bad color")
		}
		c[i] = uint8(v)
	}
	return c, nil
}

func (p *parser) size(sc *Scene, args []string) *ParseError {
	if len(args) != 2 {
		return p.fail("wrong number of fields")
	}
	w, ok1 := ParseInt(args[0], 1, 4096)
	h, ok2 := ParseInt(args[1], 1, 4096)
	if !ok1 || !ok2 {
		return p.fail("bad size")
	}
	sc.Width, sc.Height = int(w), int(h)
	return nil
}

func (p *parser) camera(sc *Scene, args []string) *ParseError {
	v, err := p.numbers(args, 10)
	if err != nil {
		return err
	}
	cam := Camera{
		Eye:  vec.Vec3{X: v[0], Y: v[1], Z: v[2]},
		Look: vec.Vec3{X: v[3], Y: v[4], Z: v[5]},
		Up:   vec.Vec3{X: v[6], Y: v[7], Z: v[8]},
		Fov:  v[9],
	}
	if !(cam.Fov > 0.0 && cam.Fov < 180.0) {
		return p.fail("bad field of view")
	}
	d := vec.Sub(cam.Eye, cam.Look)
	if vec.Length(d) == 0.0 {
		return p.fail("degenerate camera")
	}
	w := vec.Normalize(d)
	if vec.Length(vec.Cross(cam.Up, w)) == 0.0 {
		return p.fail("degenerate camera")
	}
	sc.Camera = cam
	return nil
}

func (p *parser) background(sc *Scene, args []string) *ParseError {
	if len(args) != 3 {
		return p.fail("wrong number of fields")
	}
	c, err := p.colors(args)
	if err != nil {
		return err
	}
	sc.Background = c
	return nil
}

func (p *parser) material(sc *Scene, args []string) (*ParseError, *IoError) {
	if len(args) < 2 {
		return p.fail("wrong number of fields"), nil
	}
	name, kind := args[0], args[1]
	if !ValidName(name) {
		return p.fail("bad name"), nil
	}
	if _, dup := sc.MaterialIndex[name]; dup {
		return p.fail("duplicate material"), nil
	}
	var mat Material
	switch kind {
	case "flat", "diffuse", "mirror":
		if len(args) != 5 {
			return p.fail("wrong number of fields"), nil
		}
		c, err := p.colors(args[2:])
		if err != nil {
			return err, nil
		}
		mk := Flat
		if kind == "diffuse" {
			mk = Diffuse
		} else if kind == "mirror" {
			mk = Mirror
		}
		mat = Material{Kind: mk, Color: c}
	case "glass":
		if len(args) != 3 {
			return p.fail("wrong number of fields"), nil
		}
		ior, ok := ParseNumber(args[2])
		if !ok {
			return p.fail("bad number"), nil
		}
		if !(ior >= 1.0 && ior <= 10.0) {
			return p.fail("bad index of refraction"), nil
		}
		mat = Material{Kind: Glass, IOR: ior}
	case "textured":
		if len(args) != 3 {
			return p.fail("wrong number of fields"), nil
		}
		if len(sc.Materials) >= MaxMaterials {
			return p.fail("too many materials"), nil
		}
		tpath := args[2]
		if tpath[0] != '/' {
			tpath = ScenePrefix(p.path) + tpath
		}
		data, err := p.readFile(tpath)
		if err != nil {
			return nil, &IoError{tpath}
		}
		tex, perr := ParseTexture(data, tpath)
		if perr != nil {
			return perr, nil
		}
		mat = Material{Kind: Textured, Tex: tex}
	default:
		return p.fail("unknown material kind"), nil
	}
	if len(sc.Materials) >= MaxMaterials {
		return p.fail("too many materials"), nil
	}
	sc.MaterialIndex[name] = len(sc.Materials)
	sc.Materials = append(sc.Materials, mat)
	return nil, nil
}

// ParseTexture decodes a strict binary PPM: exactly "P6\n<w> <h>\n255\n"
// (1..4 digits without a leading zero, each at most 4096) followed by
// exactly w*h*3 bytes. Errors are at line 0 of path.
func ParseTexture(data []byte, path string) (*Texture, *ParseError) {
	bad := func(msg string) (*Texture, *ParseError) { return nil, &ParseError{path, 0, msg} }
	i := 0
	dim := func(term byte) (int, bool) {
		s := i
		for i < len(data) && isDigit(data[i]) && i-s < 4 {
			i++
		}
		n := i - s
		if n == 0 || data[s] == '0' || i >= len(data) || data[i] != term {
			return 0, false
		}
		v := 0
		for k := s; k < i; k++ {
			v = v*10 + int(data[k]-'0')
		}
		i++
		return v, true
	}
	if len(data) < 3 || data[0] != 'P' || data[1] != '6' || data[2] != '\n' {
		return bad("bad texture header")
	}
	i = 3
	w, ok := dim(' ')
	if !ok {
		return bad("bad texture header")
	}
	h, ok := dim('\n')
	if !ok {
		return bad("bad texture header")
	}
	if len(data)-i < 4 || string(data[i:i+4]) != "255\n" {
		return bad("bad texture header")
	}
	i += 4
	if w > 4096 || h > 4096 {
		return bad("bad texture size")
	}
	if len(data)-i != w*h*3 {
		return bad("bad texture size")
	}
	return &Texture{W: w, H: h, Data: data[i:]}, nil
}

func (p *parser) light(sc *Scene, args []string) *ParseError {
	v, err := p.numbers(args, 6)
	if err != nil {
		return err
	}
	// The oracle checks the limit before the intensities.
	if len(sc.Lights) >= MaxLights {
		return p.fail("too many lights")
	}
	if v[3] < 0.0 || v[4] < 0.0 || v[5] < 0.0 {
		return p.fail("bad intensity")
	}
	sc.Lights = append(sc.Lights, Light{Pos: vec.Vec3{X: v[0], Y: v[1], Z: v[2]},
		Intensity: [3]float64{v[3], v[4], v[5]}})
	return nil
}

func (p *parser) ambient(sc *Scene, args []string) *ParseError {
	v, err := p.numbers(args, 3)
	if err != nil {
		return err
	}
	if v[0] < 0.0 || v[1] < 0.0 || v[2] < 0.0 {
		return p.fail("bad intensity")
	}
	sc.Ambient = [3]float64{v[0], v[1], v[2]}
	return nil
}

func (p *parser) sphere(sc *Scene, args []string) *ParseError {
	if len(args) != 5 {
		return p.fail("wrong number of fields")
	}
	mi, ok := sc.MaterialIndex[args[0]]
	if !ok {
		return p.fail("unknown material")
	}
	v, err := p.numbers(args[1:], 4)
	if err != nil {
		return err
	}
	if v[3] <= 0.0 {
		return p.fail("bad radius")
	}
	if sc.NumPrims() >= MaxPrims {
		return p.fail("too many primitives")
	}
	sc.Prims = append(sc.Prims, Prim{Kind: KindSphere, Mat: int32(mi), UV: -1,
		A: vec.Vec3{X: v[0], Y: v[1], Z: v[2]}, Radius: v[3]})
	return nil
}

func (p *parser) triangle(sc *Scene, args []string) *ParseError {
	if len(args) != 10 {
		return p.fail("wrong number of fields")
	}
	mi, ok := sc.MaterialIndex[args[0]]
	if !ok {
		return p.fail("unknown material")
	}
	v, err := p.numbers(args[1:], 9)
	if err != nil {
		return err
	}
	if sc.NumPrims() >= MaxPrims {
		return p.fail("too many primitives")
	}
	sc.Prims = append(sc.Prims, Prim{Kind: KindTriangle, Mat: int32(mi), UV: -1,
		A: vec.Vec3{X: v[0], Y: v[1], Z: v[2]},
		B: vec.Vec3{X: v[3], Y: v[4], Z: v[5]},
		C: vec.Vec3{X: v[6], Y: v[7], Z: v[8]}})
	return nil
}

// ScenePrefix is the scene path up to and including its last '/', or "".
func ScenePrefix(path string) string {
	for i := len(path) - 1; i >= 0; i-- {
		if path[i] == '/' {
			return path[:i+1]
		}
	}
	return ""
}

func (p *parser) mesh(sc *Scene, args []string) (*ParseError, *IoError) {
	if len(args) != 2 {
		return p.fail("wrong number of fields"), nil
	}
	mi, ok := sc.MaterialIndex[args[0]]
	if !ok {
		return p.fail("unknown material"), nil
	}
	objPath := args[1]
	if objPath[0] != '/' {
		objPath = ScenePrefix(p.path) + objPath
	}
	data, err := p.readFile(objPath)
	if err != nil {
		return nil, &IoError{objPath}
	}
	return ParseOBJ(data, objPath, int32(mi), sc), nil
}

// NumPrims is the number of primitives across all kinds.
func (sc *Scene) NumPrims() int { return len(sc.Prims) }
