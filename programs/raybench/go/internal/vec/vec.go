// Package vec holds binary64 vector math in the exact operation order of
// spec/m1.md. Every product that feeds an addition is wrapped in an explicit
// float64 conversion: the Go spec then forbids fusing it into an FMA on any
// architecture.
package vec

import "math"

// Vec3 is a 3-component binary64 vector.
type Vec3 struct{ X, Y, Z float64 }

// Sub returns a - b componentwise.
func Sub(a, b Vec3) Vec3 { return Vec3{a.X - b.X, a.Y - b.Y, a.Z - b.Z} }

// Add returns a + b componentwise.
func Add(a, b Vec3) Vec3 { return Vec3{a.X + b.X, a.Y + b.Y, a.Z + b.Z} }

// Scale returns a * s componentwise.
func Scale(a Vec3, s float64) Vec3 { return Vec3{a.X * s, a.Y * s, a.Z * s} }

// Dot is (a.x*b.x + a.y*b.y) + a.z*b.z.
func Dot(a, b Vec3) float64 {
	xy := float64(a.X*b.X) + float64(a.Y*b.Y)
	return xy + float64(a.Z*b.Z)
}

// Cross is (a.y*b.z - a.z*b.y, a.z*b.x - a.x*b.z, a.x*b.y - a.y*b.x).
func Cross(a, b Vec3) Vec3 {
	return Vec3{
		float64(a.Y*b.Z) - float64(a.Z*b.Y),
		float64(a.Z*b.X) - float64(a.X*b.Z),
		float64(a.X*b.Y) - float64(a.Y*b.X),
	}
}

// Length is sqrt(dot(a,a)).
func Length(a Vec3) float64 { return math.Sqrt(Dot(a, a)) }

// Normalize divides each component by Length(a).
func Normalize(a Vec3) Vec3 {
	l := Length(a)
	return Vec3{a.X / l, a.Y / l, a.Z / l}
}

// PI is the spec's decimal literal.
const PI = 3.141592653589793

// TanHalfFov is the spec's libm-free tan(fov/2), fov in degrees.
func TanHalfFov(fov float64) float64 {
	piOver360 := float64(PI) / 360.0
	x := fov * piOver360
	x2 := x * x
	var sa, ca [11]float64
	sa[0], ca[0] = 1.0, 1.0
	for k := 1; k <= 10; k++ {
		sa[k] = sa[k-1] / float64(-((2 * k) * (2*k + 1)))
		ca[k] = ca[k-1] / float64(-((2*k - 1) * (2 * k)))
	}
	ps, pc := sa[10], ca[10]
	for k := 9; k >= 0; k-- {
		ps = float64(ps*x2) + sa[k]
		pc = float64(pc*x2) + ca[k]
	}
	return float64(x*ps) / pc
}
