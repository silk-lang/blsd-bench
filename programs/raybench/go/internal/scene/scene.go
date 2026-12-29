// Package scene parses the .ray scene format of spec/m1.md.
package scene

import (
	"fmt"

	"raybench/internal/vec"
)

// Limits from the spec.
const (
	MaxLine      = 4096
	MaxFile      = 64 * 1024 * 1024
	MaxPrims     = 1000000
	MaxMaterials = 1000
	MaxCoord     = 1000000.0
)

// MaxLights is the spec's light limit (spec/m3.md).
const MaxLights = 64

// MaterialKind enumerates material kinds.
type MaterialKind int

const (
	Flat MaterialKind = iota
	Diffuse
	Mirror
	Glass
	Textured
)

// Texture is a decoded P6 texture: W*H*3 bytes, rows top to bottom as in
// the file.
type Texture struct {
	W, H int
	Data []byte
}

// Material is a surface description. Color is used by flat, diffuse and
// mirror; IOR by glass; Tex by textured.
type Material struct {
	Kind  MaterialKind
	Color [3]uint8
	IOR   float64
	Tex   *Texture
}

// Light is a point light with linear RGB intensity.
type Light struct {
	Pos       vec.Vec3
	Intensity [3]float64
}

// PrimKind distinguishes primitive kinds.
type PrimKind uint8

const (
	KindSphere PrimKind = iota
	KindTriangle
)

// Prim is one primitive. Spheres use A (center) and Radius; triangles use
// A, B, C (v0, v1, v2 as written) and UV (index into Scene.UVs, -1 if none).
type Prim struct {
	Kind    PrimKind
	Mat     int32
	UV      int32
	A, B, C vec.Vec3
	Radius  float64
}

// UVSet holds the texture coordinates of one triangle's three vertices.
type UVSet [3][2]float64

// Camera is the raw camera directive.
type Camera struct {
	Eye, Look, Up vec.Vec3
	Fov           float64
}

// Scene is a parsed scene. Primitive IDs are indices into Prims (spheres,
// triangles and mesh faces share one numbering, in order of appearance).
type Scene struct {
	Width, Height int
	Camera        Camera
	Background    [3]uint8
	Materials     []Material
	Lights        []Light
	Ambient       [3]float64
	MaterialIndex map[string]int
	Prims         []Prim
	UVs           []UVSet
}

// ParseError is a scene error at a physical line (0 for whole-file checks).
type ParseError struct {
	Path string
	Line int
	Msg  string
}

func (e *ParseError) Error() string {
	return fmt.Sprintf("%s:%d: %s", e.Path, e.Line, e.Msg)
}
