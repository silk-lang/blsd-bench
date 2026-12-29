package scene

import "raybench/internal/vec"

// MaxVerts limits both `v` and `vt` statements in one OBJ file.
const MaxVerts = 10000000

// parseRef parses `[0-9]{1,10}` or `[0-9]{1,10}/[0-9]{1,10}`. vt is -1 when
// the reference has no texture index.
func parseRef(tok []byte) (v, vt int64, ok bool) {
	i := 0
	num := func() (int64, bool) {
		s := i
		var n int64
		for i < len(tok) && isDigit(tok[i]) {
			n = n*10 + int64(tok[i]-'0')
			i++
		}
		d := i - s
		return n, d >= 1 && d <= 10
	}
	v, ok = num()
	if !ok {
		return 0, 0, false
	}
	vt = -1
	if i < len(tok) && tok[i] == '/' {
		i++
		vt, ok = num()
		if !ok {
			return 0, 0, false
		}
	}
	if i != len(tok) {
		return 0, 0, false
	}
	return v, vt, true
}

// ParseOBJ parses the OBJ subset of spec/m2.md and appends its faces to
// sc.Prims as triangles with material mat. path is used verbatim in errors.
func ParseOBJ(data []byte, path string, mat int32, sc *Scene) *ParseError {
	var verts []vec.Vec3
	var uvs [][2]float64
	return forEachLine(data, path, func(no int, toks [][]byte) *ParseError {
		fail := func(msg string) *ParseError { return &ParseError{path, no, msg} }
		kw, args := toks[0], toks[1:]
		switch string(kw) {
		case "v":
			if len(args) != 3 {
				return fail("wrong number of fields")
			}
			var c [3]float64
			for k, t := range args {
				x, ok := parseNumber(t)
				if !ok {
					return fail("bad number")
				}
				c[k] = x
			}
			if len(verts) >= MaxVerts {
				return fail("too many vertices")
			}
			verts = append(verts, vec.Vec3{X: c[0], Y: c[1], Z: c[2]})
		case "vt":
			if len(args) != 2 {
				return fail("wrong number of fields")
			}
			var c [2]float64
			for k, t := range args {
				x, ok := parseNumber(t)
				if !ok {
					return fail("bad number")
				}
				c[k] = x
			}
			if len(uvs) >= MaxVerts {
				return fail("too many texture coordinates")
			}
			uvs = append(uvs, c)
		case "f":
			if len(args) != 3 {
				return fail("wrong number of fields")
			}
			var vi, ti [3]int64
			for k, t := range args {
				a, b, ok := parseRef(t)
				if !ok {
					return fail("bad face reference")
				}
				vi[k], ti[k] = a, b
			}
			withUV := ti[0] >= 0
			for k := 1; k < 3; k++ {
				if (ti[k] >= 0) != withUV {
					return fail("mixed face reference forms")
				}
			}
			for k := 0; k < 3; k++ {
				if vi[k] < 1 || vi[k] > int64(len(verts)) {
					return fail("vertex index out of range")
				}
				if withUV && (ti[k] < 1 || ti[k] > int64(len(uvs))) {
					return fail("texture index out of range")
				}
			}
			if sc.NumPrims() >= MaxPrims {
				return fail("too many primitives")
			}
			uv := int32(-1)
			if withUV {
				uv = int32(len(sc.UVs))
				sc.UVs = append(sc.UVs, UVSet{uvs[ti[0]-1], uvs[ti[1]-1], uvs[ti[2]-1]})
			}
			sc.Prims = append(sc.Prims, Prim{Kind: KindTriangle, Mat: mat, UV: uv,
				A: verts[vi[0]-1], B: verts[vi[1]-1], C: verts[vi[2]-1]})
		default:
			return fail("unknown statement")
		}
		return nil
	})
}
