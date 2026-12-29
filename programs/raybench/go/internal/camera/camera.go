// Package camera builds primary rays per spec/m1.md.
package camera

import (
	"raybench/internal/scene"
	"raybench/internal/vec"
)

// Camera holds the precomputed basis.
type Camera struct {
	Eye     vec.Vec3
	U, V, W vec.Vec3
	H       float64
	Width   float64
	Height  float64
	Aspect  float64
}

// New derives the camera basis from a parsed scene.
func New(sc *scene.Scene) *Camera {
	c := sc.Camera
	w := vec.Normalize(vec.Sub(c.Eye, c.Look))
	u := vec.Normalize(vec.Cross(c.Up, w))
	v := vec.Cross(w, u)
	W := float64(sc.Width)
	H := float64(sc.Height)
	return &Camera{Eye: c.Eye, U: u, V: v, W: w, H: vec.TanHalfFov(c.Fov), Width: W, Height: H, Aspect: W / H}
}

// Ray returns origin and normalized direction for pixel (i, j) with subpixel
// offset (sx, sy).
func (c *Camera) Ray(i, j int, sx, sy float64) (vec.Vec3, vec.Vec3) {
	px := (((2.0 * (float64(i) + sx)) / c.Width) - 1.0) * c.H
	px = px * c.Aspect
	py := (1.0 - ((2.0 * (float64(j) + sy)) / c.Height)) * c.H
	u, v, w := c.U, c.V, c.W
	d := vec.Vec3{
		X: (float64(u.X*px) + float64(v.X*py)) - w.X,
		Y: (float64(u.Y*px) + float64(v.Y*py)) - w.Y,
		Z: (float64(u.Z*px) + float64(v.Z*py)) - w.Z,
	}
	return c.Eye, vec.Normalize(d)
}
