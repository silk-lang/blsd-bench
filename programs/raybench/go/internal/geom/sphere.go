// Package geom holds ray-primitive intersection, the BVH and closest-hit
// queries of spec/m2.md. Every product that feeds an addition or subtraction
// is wrapped in an explicit float64 conversion so it is never fused (FMA).
package geom

import (
	"math"

	"raybench/internal/vec"
)

// TMIN, TMAX and ROBUST are the spec's constants.
const (
	TMIN   = 1e-9
	TMAX   = 1e30
	ROBUST = 1.000000001
)

// HitSphere returns (t, true) for the nearest root with tmin < t <= tlim;
// d must be normalized.
func HitSphere(o, d, c vec.Vec3, r, tmin, tlim float64) (float64, bool) {
	oc := vec.Sub(o, c)
	b := vec.Dot(oc, d)
	cc := vec.Dot(oc, oc) - float64(r*r)
	disc := float64(b*b) - cc
	if disc < 0 {
		return 0, false
	}
	s := math.Sqrt(disc)
	t := -b - s
	if t > tmin && t <= tlim {
		return t, true
	}
	t = -b + s
	if t > tmin && t <= tlim {
		return t, true
	}
	return 0, false
}

// HitTriangle is the two-sided Moller-Trumbore test with e1 = v1 - v0,
// e2 = v2 - v0. It returns t, u, v for tmin < t <= tlim.
func HitTriangle(o, d, v0, e1, e2 vec.Vec3, tmin, tlim float64) (t, u, v float64, ok bool) {
	p := vec.Cross(d, e2)
	det := vec.Dot(e1, p)
	if det == 0.0 {
		return
	}
	inv := 1.0 / det
	s := vec.Sub(o, v0)
	u = vec.Dot(s, p) * inv
	if u < 0.0 || u > 1.0 {
		return
	}
	q := vec.Cross(s, e1)
	v = vec.Dot(d, q) * inv
	if v < 0.0 || u+v > 1.0 {
		return
	}
	t = vec.Dot(e2, q) * inv
	if t > tmin && t <= tlim {
		ok = true
	}
	return
}

// Ray is a ray with its precomputed reciprocal direction (0 where d is 0).
type Ray struct {
	O, D vec.Vec3
	Inv  [3]float64
	o, d [3]float64
	// fast is true when every slab applies with a finite nonzero inv;
	// near/far index the node bounds (lo 0..2, hi 3..5) per axis.
	fast      bool
	near, far [3]int
}

// NewRay precomputes the per-ray data of the box test.
func NewRay(o, d vec.Vec3) Ray {
	r := Ray{O: o, D: d, o: [3]float64{o.X, o.Y, o.Z}, d: [3]float64{d.X, d.Y, d.Z}}
	for a := 0; a < 3; a++ {
		if r.d[a] != 0.0 {
			r.Inv[a] = 1.0 / r.d[a]
		}
	}
	// The fast path picks the near and far slab by the sign of inv. That
	// equals the spec's compare-and-swap whenever every inv is finite and
	// nonzero (no NaN can arise; rounding is monotone).
	r.fast = true
	for a := 0; a < 3; a++ {
		if r.d[a] == 0.0 || math.IsInf(r.Inv[a], 0) || r.Inv[a] == 0.0 {
			r.fast = false
		}
		if r.Inv[a] < 0 {
			r.near[a], r.far[a] = a+3, a
		} else {
			r.near[a], r.far[a] = a, a+3
		}
	}
	return r
}

// box is HitBox on a node's bounds b (lo then hi). Since tnear only grows
// and tfar only shrinks, testing tnear > tfar once at the end gives the
// same answer as testing after every axis.
func (r *Ray) box(b *[6]float64, tlim float64) (float64, bool) {
	if !r.fast {
		return HitBox(r, (*[3]float64)(b[0:3]), (*[3]float64)(b[3:6]), TMIN, tlim)
	}
	tnear, tfar := float64(TMIN), tlim*ROBUST
	t1 := (b[r.near[0]] - r.o[0]) * r.Inv[0]
	t2 := (b[r.far[0]] - r.o[0]) * r.Inv[0] * ROBUST
	if t1 > tnear {
		tnear = t1
	}
	if t2 < tfar {
		tfar = t2
	}
	t1 = (b[r.near[1]] - r.o[1]) * r.Inv[1]
	t2 = (b[r.far[1]] - r.o[1]) * r.Inv[1] * ROBUST
	if t1 > tnear {
		tnear = t1
	}
	if t2 < tfar {
		tfar = t2
	}
	t1 = (b[r.near[2]] - r.o[2]) * r.Inv[2]
	t2 = (b[r.far[2]] - r.o[2]) * r.Inv[2] * ROBUST
	if t1 > tnear {
		tnear = t1
	}
	if t2 < tfar {
		tfar = t2
	}
	return tnear, !(tnear > tfar)
}

// HitBox is the spec's slab test with ROBUST slack; it returns tnear.
func HitBox(r *Ray, lo, hi *[3]float64, tmin, tlim float64) (float64, bool) {
	tnear, tfar := tmin, tlim*ROBUST
	for a := 0; a < 3; a++ {
		if r.d[a] == 0.0 {
			if r.o[a] < lo[a] || r.o[a] > hi[a] {
				return 0, false
			}
			continue
		}
		t1 := (lo[a] - r.o[a]) * r.Inv[a]
		t2 := (hi[a] - r.o[a]) * r.Inv[a]
		if t1 > t2 {
			t1, t2 = t2, t1
		}
		t2 = t2 * ROBUST
		if t1 > tnear {
			tnear = t1
		}
		if t2 < tfar {
			tfar = t2
		}
		if tnear > tfar {
			return 0, false
		}
	}
	return tnear, true
}
