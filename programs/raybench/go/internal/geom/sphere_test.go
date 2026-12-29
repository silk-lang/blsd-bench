package geom

import (
	"testing"

	"raybench/internal/scene"
	"raybench/internal/vec"
)

func TestHitSphere(t *testing.T) {
	o := vec.Vec3{}
	d := vec.Vec3{Z: -1}
	if tt, ok := HitSphere(o, d, vec.Vec3{Z: -3}, 1, TMIN, TMAX); !ok || tt != 2 {
		t.Errorf("front hit: %v %v", tt, ok)
	}
	if tt, ok := HitSphere(o, d, vec.Vec3{}, 1, TMIN, TMAX); !ok || tt != 1 {
		t.Errorf("inside: %v %v", tt, ok)
	}
	if _, ok := HitSphere(o, d, vec.Vec3{Z: 3}, 1, TMIN, TMAX); ok {
		t.Error("behind should miss")
	}
	// The upper bound is inclusive in m2.
	if tt, ok := HitSphere(o, d, vec.Vec3{Z: -3}, 1, TMIN, 2); !ok || tt != 2 {
		t.Error("t == tlim must hit")
	}
}

func TestHitTriangle(t *testing.T) {
	o := vec.Vec3{X: 0.25, Y: 0.25, Z: 1}
	d := vec.Vec3{Z: -1}
	v0 := vec.Vec3{}
	e1 := vec.Vec3{X: 1}
	e2 := vec.Vec3{Y: 1}
	if tt, _, _, ok := HitTriangle(o, d, v0, e1, e2, TMIN, TMAX); !ok || tt != 1 {
		t.Errorf("front: %v %v", tt, ok)
	}
	// Two-sided: reversed winding still hits.
	if tt, _, _, ok := HitTriangle(o, d, v0, e2, e1, TMIN, TMAX); !ok || tt != 1 {
		t.Errorf("back: %v %v", tt, ok)
	}
	// Edge counts as inside.
	if _, _, _, ok := HitTriangle(vec.Vec3{X: 0.5, Z: 1}, d, v0, e1, e2, TMIN, TMAX); !ok {
		t.Error("edge should hit")
	}
	if _, _, _, ok := HitTriangle(vec.Vec3{X: 0.75, Y: 0.75, Z: 1}, d, v0, e1, e2, TMIN, TMAX); ok {
		t.Error("outside should miss")
	}
	// Degenerate triangle never hits.
	if _, _, _, ok := HitTriangle(o, d, v0, e1, e1, TMIN, TMAX); ok {
		t.Error("degenerate should miss")
	}
}

func TestBVHMatchesBrute(t *testing.T) {
	var prims []scene.Prim
	for i := 0; i < 50; i++ {
		x := float64(i%7) - 3
		y := float64(i%5) - 2
		if i%2 == 0 {
			prims = append(prims, scene.Prim{Kind: scene.KindSphere, A: vec.Vec3{X: x, Y: y, Z: -5 - float64(i%3)}, Radius: 0.4})
		} else {
			a := vec.Vec3{X: x, Y: y, Z: -4}
			prims = append(prims, scene.Prim{Kind: scene.KindTriangle, A: a,
				B: vec.Add(a, vec.Vec3{X: 0.8}), C: vec.Add(a, vec.Vec3{Y: 0.8})})
		}
	}
	bv := Build(prims)
	if bv.Leaves == 0 || len(bv.Nodes) != 2*bv.Leaves-1 {
		t.Fatalf("bad tree: %d nodes %d leaves", len(bv.Nodes), bv.Leaves)
	}
	tb := NewTracer(bv, NewGeometry(prims, bv.Order))
	tl := NewTracer(nil, NewGeometry(prims, nil))
	for j := 0; j < 40; j++ {
		for i := 0; i < 40; i++ {
			d := vec.Normalize(vec.Vec3{X: float64(i-20) / 20, Y: float64(j-20) / 20, Z: -1})
			id1, t1 := tb.Closest(vec.Vec3{}, d)
			id2, t2 := tl.Brute(vec.Vec3{}, d)
			if id1 != id2 || t1 != t2 {
				t.Fatalf("ray %d,%d: bvh %d %v brute %d %v", i, j, id1, t1, id2, t2)
			}
		}
	}
}

func TestEmptyBVH(t *testing.T) {
	bv := Build(nil)
	if len(bv.Nodes) != 0 || bv.Digest() != 0xcbf29ce484222325 {
		t.Fatal("empty tree")
	}
	tr := NewTracer(bv, NewGeometry(nil, nil))
	if id, _ := tr.Closest(vec.Vec3{}, vec.Vec3{Z: -1}); id != -1 || tr.Ctr.Boxes != 0 {
		t.Fatal("empty trace")
	}
}

func TestBoxFastPathMatchesSpec(t *testing.T) {
	seed := uint64(12345)
	rnd := func() float64 {
		seed = seed*6364136223846793005 + 1442695040888963407
		return float64(int64(seed>>11)%2001-1000) / 250
	}
	for i := 0; i < 200000; i++ {
		o := vec.Vec3{X: rnd(), Y: rnd(), Z: rnd()}
		d := vec.Vec3{X: rnd(), Y: rnd(), Z: rnd()}
		if i%7 == 0 {
			d.Y = 0
		}
		if d.X == 0 && d.Y == 0 && d.Z == 0 {
			continue
		}
		r := NewRay(o, d)
		lo := [3]float64{rnd(), rnd(), rnd()}
		hi := lo
		for a := 0; a < 3; a++ {
			if i%5 != 0 {
				hi[a] += rnd() * rnd()
				if hi[a] < lo[a] {
					hi[a] = lo[a]
				}
			}
		}
		b := [6]float64{lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]}
		tlim := float64(TMAX)
		if i%3 == 0 {
			tlim = rnd() * rnd()
		}
		t1, ok1 := r.box(&b, tlim)
		t2, ok2 := HitBox(&r, &lo, &hi, TMIN, tlim)
		if ok1 != ok2 || (ok1 && t1 != t2) {
			t.Fatalf("case %d: fast %v %v spec %v %v", i, t1, ok1, t2, ok2)
		}
	}
}
