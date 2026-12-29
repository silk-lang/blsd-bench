package geom

import (
	"encoding/binary"
	"math"
	"slices"

	"raybench/internal/scene"
	"raybench/internal/vec"
)

// leafMax is the largest leaf size.
const leafMax = 4

// Node is a flat preorder BVH node. B holds lo.x lo.y lo.z hi.x hi.y hi.z.
// Interior: Count == 0, the left child is the next node and Index is the
// right child. Leaf: Index is the offset into BVH.Order, Count is 1..leafMax.
type Node struct {
	B     [6]float64
	Index int32
	Count int32
}

func mkNode(lo, hi [3]float64, index, count int32) Node {
	return Node{B: [6]float64{lo[0], lo[1], lo[2], hi[0], hi[1], hi[2]}, Index: index, Count: count}
}

// BVH is the flat preorder hierarchy plus the final primitive permutation.
type BVH struct {
	Nodes  []Node
	Order  []int32 // primitive IDs in leaf order
	Leaves int
	Depth  int
}

func fmin(a, b float64) float64 {
	if a < b {
		return a
	}
	return b
}

func fmax(a, b float64) float64 {
	if a > b {
		return a
	}
	return b
}

// PrimBounds returns the spec's bounds of a primitive.
func PrimBounds(p *scene.Prim) (lo, hi [3]float64) {
	a := [3]float64{p.A.X, p.A.Y, p.A.Z}
	if p.Kind == scene.KindSphere {
		r := p.Radius
		for k := 0; k < 3; k++ {
			lo[k] = a[k] - r
			hi[k] = a[k] + r
		}
		return
	}
	b := [3]float64{p.B.X, p.B.Y, p.B.Z}
	c := [3]float64{p.C.X, p.C.Y, p.C.Z}
	for k := 0; k < 3; k++ {
		lo[k] = fmin(fmin(a[k], b[k]), c[k])
		hi[k] = fmax(fmax(a[k], b[k]), c[k])
	}
	return
}

type buildItem struct {
	s, e, parent, depth int
}

// Build constructs the BVH over all primitives (spec/m2.md, BVH).
func Build(prims []scene.Prim) *BVH {
	n := len(prims)
	bv := &BVH{}
	if n == 0 {
		return bv
	}
	type box struct{ lo, hi [3]float64 }
	bounds := make([]box, n)
	cent := make([][3]float64, n)
	for i := range prims {
		lo, hi := PrimBounds(&prims[i])
		bounds[i] = box{lo, hi}
		for a := 0; a < 3; a++ {
			cent[i][a] = (lo[a] + hi[a]) * 0.5
		}
	}
	ids := make([]int32, n)
	for i := range ids {
		ids[i] = int32(i)
	}
	bv.Order = ids
	// A binary tree with leaves of 1..leafMax primitives has at most 2n-1 nodes.
	bv.Nodes = make([]Node, 0, 2*((n+1)/2))
	stack := []buildItem{{0, n, -1, 0}}
	for len(stack) > 0 {
		it := stack[len(stack)-1]
		stack = stack[:len(stack)-1]
		s, e := it.s, it.e
		idx := len(bv.Nodes)
		if it.parent >= 0 {
			bv.Nodes[it.parent].Index = int32(idx)
		}
		if it.depth > bv.Depth {
			bv.Depth = it.depth
		}
		b0 := &bounds[ids[s]]
		lo, hi := b0.lo, b0.hi
		for k := s + 1; k < e; k++ {
			b := &bounds[ids[k]]
			for a := 0; a < 3; a++ {
				lo[a] = fmin(lo[a], b.lo[a])
				hi[a] = fmax(hi[a], b.hi[a])
			}
		}
		cnt := e - s
		if cnt <= leafMax {
			bv.Nodes = append(bv.Nodes, mkNode(lo, hi, int32(s), int32(cnt)))
			bv.Leaves++
			continue
		}
		clo := cent[ids[s]]
		chi := clo
		for k := s + 1; k < e; k++ {
			c := &cent[ids[k]]
			for a := 0; a < 3; a++ {
				clo[a] = fmin(clo[a], c[a])
				chi[a] = fmax(chi[a], c[a])
			}
		}
		var ext [3]float64
		for a := 0; a < 3; a++ {
			ext[a] = chi[a] - clo[a]
		}
		axis := 0
		if ext[1] > ext[axis] {
			axis = 1
		}
		if ext[2] > ext[axis] {
			axis = 2
		}
		// Keys (center, ID) are unique, so an unstable sort gives the
		// stable order.
		slices.SortFunc(ids[s:e], func(x, y int32) int {
			cx, cy := cent[x][axis], cent[y][axis]
			if cx < cy {
				return -1
			}
			if cx > cy {
				return 1
			}
			if x < y {
				return -1
			}
			if x > y {
				return 1
			}
			return 0
		})
		mid := s + cnt/2
		bv.Nodes = append(bv.Nodes, mkNode(lo, hi, 0, 0))
		stack = append(stack, buildItem{mid, e, idx, it.depth + 1}, buildItem{s, mid, -2, it.depth + 1})
	}
	return bv
}

// Digest is the spec's 64-bit FNV-1a over the serialized nodes.
func (bv *BVH) Digest() uint64 {
	const prime = 0x100000001b3
	h := uint64(0xcbf29ce484222325)
	var buf []byte
	for i := range bv.Nodes {
		nd := &bv.Nodes[i]
		buf = buf[:0]
		if nd.Count == 0 {
			buf = append(buf, 0)
			buf = binary.LittleEndian.AppendUint32(buf, uint32(nd.Index))
		} else {
			buf = append(buf, 1)
			buf = binary.LittleEndian.AppendUint32(buf, uint32(nd.Count))
			for k := nd.Index; k < nd.Index+nd.Count; k++ {
				buf = binary.LittleEndian.AppendUint32(buf, uint32(bv.Order[k]))
			}
		}
		for a := 0; a < 6; a++ {
			buf = binary.LittleEndian.AppendUint64(buf, math.Float64bits(nd.B[a]))
		}
		for _, c := range buf {
			h ^= uint64(c)
			h *= prime
		}
	}
	return h
}

// GPrim is a primitive in intersection-ready form. Sphere: P[0:3] center,
// P[3] radius. Triangle: P[0:3] v0, P[3:6] e1, P[6:9] e2.
type GPrim struct {
	P    [9]float64
	Kind scene.PrimKind
}

// Geometry holds primitives in some order; ID[k] is the primitive ID of
// entry k.
type Geometry struct {
	Prims []GPrim
	ID    []int32
}

// NewGeometry lays out the primitives in the given order (nil: ID order).
func NewGeometry(prims []scene.Prim, order []int32) *Geometry {
	n := len(prims)
	g := &Geometry{Prims: make([]GPrim, n), ID: make([]int32, n)}
	for k := 0; k < n; k++ {
		id := int32(k)
		if order != nil {
			id = order[k]
		}
		p := &prims[id]
		gp := &g.Prims[k]
		gp.Kind = p.Kind
		if p.Kind == scene.KindSphere {
			gp.P = [9]float64{p.A.X, p.A.Y, p.A.Z, p.Radius}
		} else {
			e1 := vec.Sub(p.B, p.A)
			e2 := vec.Sub(p.C, p.A)
			gp.P = [9]float64{p.A.X, p.A.Y, p.A.Z, e1.X, e1.Y, e1.Z, e2.X, e2.Y, e2.Z}
		}
		g.ID[k] = id
	}
	return g
}

// Hit tests entry k with tmin < t <= tlim.
func (g *Geometry) Hit(k int, r *Ray, tmin, tlim float64) (float64, bool) {
	p := &g.Prims[k]
	if p.Kind == scene.KindSphere {
		return HitSphere(r.O, r.D, vec.Vec3{X: p.P[0], Y: p.P[1], Z: p.P[2]}, p.P[3], tmin, tlim)
	}
	t, _, _, ok := HitTriangle(r.O, r.D,
		vec.Vec3{X: p.P[0], Y: p.P[1], Z: p.P[2]},
		vec.Vec3{X: p.P[3], Y: p.P[4], Z: p.P[5]},
		vec.Vec3{X: p.P[6], Y: p.P[7], Z: p.P[8]}, tmin, tlim)
	return t, ok
}

// Counters are the traversal counters of spec/m2.md.
type Counters struct {
	Nodes, Boxes, Prims int64
}

// Add accumulates c2 into c.
func (c *Counters) Add(c2 Counters) {
	c.Nodes += c2.Nodes
	c.Boxes += c2.Boxes
	c.Prims += c2.Prims
}

type stackEntry struct {
	node int32
	tn   float64
}

// Tracer runs closest-hit queries; it owns a reusable traversal stack and
// its counters, so use one Tracer per goroutine.
type Tracer struct {
	BVH   *BVH
	Geo   *Geometry // in BVH order for Closest, ID order for Brute
	Ctr   Counters
	stack []stackEntry
}

// NewTracer prepares a tracer over the BVH (geometry laid out in its order).
func NewTracer(bv *BVH, geo *Geometry) *Tracer {
	return &Tracer{BVH: bv, Geo: geo, stack: make([]stackEntry, 0, 64)}
}

// Closest is the BVH traversal of spec/m2.md. It returns (-1, TMAX) on a miss.
func (tr *Tracer) Closest(o, d vec.Vec3) (int, float64) {
	return tr.ClosestLim(o, d, TMAX)
}

// ClosestLim is Closest with tlim instead of TMAX (shadow rays, spec/m3.md).
// It returns (-1, tlim) on a miss.
func (tr *Tracer) ClosestLim(o, d vec.Vec3, tlim float64) (int, float64) {
	bestT, bestID := tlim, int32(-1)
	nodes := tr.BVH.Nodes
	if len(nodes) == 0 {
		return -1, bestT
	}
	r := NewRay(o, d)
	tr.Ctr.Boxes++
	tn, ok := r.box(&nodes[0].B, bestT)
	if !ok {
		return -1, bestT
	}
	geo := tr.Geo
	var nNodes, nBoxes, nPrims int64
	stack := append(tr.stack[:0], stackEntry{0, tn})
	for len(stack) > 0 {
		top := stack[len(stack)-1]
		stack = stack[:len(stack)-1]
		if top.tn > bestT*ROBUST {
			continue
		}
		nNodes++
		nd := &nodes[top.node]
		if nd.Count > 0 {
			end := int(nd.Index + nd.Count)
			for k := int(nd.Index); k < end; k++ {
				nPrims++
				t, hit := geo.Hit(k, &r, TMIN, bestT)
				if hit {
					id := geo.ID[k]
					if t < bestT || id < bestID {
						bestT, bestID = t, id
					}
				}
			}
			continue
		}
		li, ri := top.node+1, nd.Index
		nBoxes += 2
		tl, okl := r.box(&nodes[li].B, bestT)
		trr, okr := r.box(&nodes[ri].B, bestT)
		if okl && okr {
			if trr < tl {
				stack = append(stack, stackEntry{li, tl}, stackEntry{ri, trr})
			} else {
				stack = append(stack, stackEntry{ri, trr}, stackEntry{li, tl})
			}
		} else if okl {
			stack = append(stack, stackEntry{li, tl})
		} else if okr {
			stack = append(stack, stackEntry{ri, trr})
		}
	}
	tr.stack = stack
	tr.Ctr.Nodes += nNodes
	tr.Ctr.Boxes += nBoxes
	tr.Ctr.Prims += nPrims
	return int(bestID), bestT
}

// Brute is the linear scan in ID order (Geo must be in ID order).
func (tr *Tracer) Brute(o, d vec.Vec3) (int, float64) {
	bestT, bestID := float64(TMAX), int32(-1)
	r := NewRay(o, d)
	geo := tr.Geo
	n := len(geo.Prims)
	for k := 0; k < n; k++ {
		t, hit := geo.Hit(k, &r, TMIN, bestT)
		if hit {
			id := int32(k)
			if t < bestT || id < bestID {
				bestT, bestID = t, id
			}
		}
	}
	tr.Ctr.Prims += int64(n)
	return int(bestID), bestT
}
