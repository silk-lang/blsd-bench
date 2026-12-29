// Package render produces the RGB image for a scene (spec/m3.md): shading,
// sampling and the tile scheduler. Every product that feeds an addition or
// subtraction is wrapped in an explicit float64 conversion so it is never
// fused into an FMA.
package render

import (
	"math"
	"sync"
	"sync/atomic"

	"raybench/internal/camera"
	"raybench/internal/geom"
	"raybench/internal/sampling"
	"raybench/internal/scene"
	"raybench/internal/vec"
)

// Tile is the tile edge in pixels.
const Tile = 16

// Offset is the spec's surface offset for secondary and shadow rays.
const Offset = 1e-6

// ambientGain scales the ambient term of shade.
const ambientGain = 1.0

// Options mirror the command line.
type Options struct {
	Workers int
	Spp     int
	Depth   int
	Seed    uint64
}

// Stats are the summed counters of a render.
type Stats struct {
	Primary, Shadow, Secondary int64
	geom.Counters
	// Tiles[k] is the number of tiles worker k rendered.
	Tiles []int64
}

// Color is linear RGB.
type Color [3]float64

// mat is the parser's material plus its color in render form (divided by
// 255).
type mat struct {
	scene.Material
	color Color
}

// surf is the per-primitive data needed after a hit, by primitive ID.
// Sphere: a = center. Triangle: a = v0, e1, e2, ng = normalize(cross(e1, e2)).
type surf struct {
	kind   scene.PrimKind
	mat    int32
	uv     int32
	a      vec.Vec3
	e1, e2 vec.Vec3
	ng     vec.Vec3
}

// shared is the read-only render state.
type shared struct {
	sc     *scene.Scene
	cam    *camera.Camera
	bv     *geom.BVH
	geo    *geom.Geometry
	bg     Color
	mats   []mat
	surfs  []surf
	lights []scene.Light
	amb    Color
}

// worker is one worker's state: its tracer (stack and traversal counters)
// and the ray counters.
type worker struct {
	*shared
	tr                         *geom.Tracer
	primary, shadow, secondary int64
	tiles                      int64
}

func newTracerFor(sh *shared) *geom.Tracer { return geom.NewTracer(sh.bv, sh.geo) }

func c255(c [3]uint8) Color {
	return Color{float64(c[0]) / 255.0, float64(c[1]) / 255.0, float64(c[2]) / 255.0}
}

func newShared(sc *scene.Scene) *shared {
	bv := geom.Build(sc.Prims)
	s := &shared{
		sc:     sc,
		cam:    camera.New(sc),
		bv:     bv,
		geo:    geom.NewGeometry(sc.Prims, bv.Order),
		bg:     c255(sc.Background),
		lights: sc.Lights,
		amb:    Color(sc.Ambient),
	}
	s.mats = make([]mat, len(sc.Materials))
	for i, m := range sc.Materials {
		s.mats[i] = mat{Material: m, color: c255(m.Color)}
	}
	s.surfs = make([]surf, len(sc.Prims))
	for i := range sc.Prims {
		p := &sc.Prims[i]
		sf := &s.surfs[i]
		sf.kind, sf.mat, sf.uv, sf.a = p.Kind, p.Mat, p.UV, p.A
		if p.Kind == scene.KindTriangle {
			sf.e1 = vec.Sub(p.B, p.A)
			sf.e2 = vec.Sub(p.C, p.A)
			sf.ng = vec.Normalize(vec.Cross(sf.e1, sf.e2))
		}
	}
	return s
}

// Render returns width*height*3 RGB bytes (rows top to bottom) and the
// summed counters. Tiles are handed out through one atomic counter; pixels
// are independent and counters are sums, so neither depends on the worker
// count.
func Render(sc *scene.Scene, opt Options) ([]byte, Stats) {
	return Prepare(sc).Render(opt)
}

// Prepared is a scene ready to render: BVH, geometry, materials and
// per-primitive surface data.
type Prepared struct{ sh *shared }

// Prepare builds the BVH and the read-only render state.
func Prepare(sc *scene.Scene) *Prepared { return &Prepared{newShared(sc)} }

// Render renders a prepared scene (see the package function Render).
func (pr *Prepared) Render(opt Options) ([]byte, Stats) {
	sh := pr.sh
	sc := sh.sc
	img := make([]byte, sc.Width*sc.Height*3)
	nw := opt.Workers
	if nw < 1 {
		nw = 1
	}
	spp := opt.Spp
	if spp < 1 {
		spp = 1
	}
	tilesX := (sc.Width + Tile - 1) / Tile
	tilesY := (sc.Height + Tile - 1) / Tile
	nTiles := int64(tilesX * tilesY)
	workers := make([]*worker, nw)
	for k := range workers {
		workers[k] = &worker{shared: sh, tr: newTracerFor(sh)}
	}
	var next atomic.Int64
	run := func(w *worker) {
		for {
			t := next.Add(1) - 1
			if t >= nTiles {
				return
			}
			w.tiles++
			tx := int(t) % tilesX
			ty := int(t) / tilesX
			x0, y0 := tx*Tile, ty*Tile
			x1, y1 := min(x0+Tile, sc.Width), min(y0+Tile, sc.Height)
			for j := y0; j < y1; j++ {
				for i := x0; i < x1; i++ {
					k := (j*sc.Width + i) * 3
					w.pixel(img[k:k+3], i, j, spp, opt.Depth, opt.Seed)
				}
			}
		}
	}
	if nw == 1 {
		run(workers[0])
	} else {
		var wg sync.WaitGroup
		start := make(chan struct{})
		for _, w := range workers {
			wg.Add(1)
			go func(w *worker) {
				defer wg.Done()
				<-start
				run(w)
			}(w)
		}
		close(start)
		wg.Wait()
	}
	var st Stats
	st.Tiles = make([]int64, nw)
	for k, w := range workers {
		st.Primary += w.primary
		st.Shadow += w.shadow
		st.Secondary += w.secondary
		st.Counters.Add(w.tr.Ctr)
		st.Tiles[k] = w.tiles
	}
	return img, st
}

// Quantize is the spec's final conversion of one channel.
func Quantize(x float64) byte {
	y := x
	if x < 0.0 {
		y = 0.0
	} else if x > 1.0 {
		y = 1.0
	}
	return byte(math.Floor(float64(255.0*y) + 0.5))
}

func (w *worker) pixel(out []byte, i, j, spp, depth int, seed uint64) {
	pix := uint64(j*w.sc.Width + i)
	var acc Color
	for s := 0; s < spp; s++ {
		sx, sy := 0.5, 0.5
		if spp > 1 {
			sx = sampling.Rand01(seed, pix, uint64(s), 0)
			sy = sampling.Rand01(seed, pix, uint64(s), 1)
		}
		o, d := w.cam.Ray(i, j, sx, sy)
		w.primary++
		c := w.trace(o, d, depth)
		acc[0] = acc[0] + c[0]
		acc[1] = acc[1] + c[1]
		acc[2] = acc[2] + c[2]
	}
	n := float64(spp)
	out[0] = Quantize(acc[0] / n)
	out[1] = Quantize(acc[1] / n)
	out[2] = Quantize(acc[2] / n)
}

func offset(p, n vec.Vec3, s float64) vec.Vec3 {
	return vec.Vec3{X: p.X + float64(n.X*s), Y: p.Y + float64(n.Y*s), Z: p.Z + float64(n.Z*s)}
}

func reflect(d, n vec.Vec3) vec.Vec3 {
	dn2 := 2.0 * vec.Dot(d, n)
	return vec.Normalize(vec.Vec3{X: d.X - float64(n.X*dn2), Y: d.Y - float64(n.Y*dn2), Z: d.Z - float64(n.Z*dn2)})
}

func texel(tex *scene.Texture, s, t float64) Color {
	fs := s - math.Floor(s)
	ft := t - math.Floor(t)
	x := int(fs * float64(tex.W))
	if x >= tex.W {
		x = tex.W - 1
	}
	y := int(ft * float64(tex.H))
	if y >= tex.H {
		y = tex.H - 1
	}
	row := tex.H - 1 - y
	k := (row*tex.W + x) * 3
	return Color{float64(tex.Data[k]) / 255.0, float64(tex.Data[k+1]) / 255.0, float64(tex.Data[k+2]) / 255.0}
}

func (w *worker) trace(o, d vec.Vec3, k int) Color {
	id, t := w.tr.Closest(o, d)
	if id < 0 {
		return w.bg
	}
	sf := &w.surfs[id]
	m := &w.mats[sf.mat]
	if m.Kind == scene.Flat {
		return m.color
	}
	p := vec.Vec3{X: o.X + float64(d.X*t), Y: o.Y + float64(d.Y*t), Z: o.Z + float64(d.Z*t)}
	var ng vec.Vec3
	if sf.kind == scene.KindSphere {
		ng = vec.Normalize(vec.Sub(p, sf.a))
	} else {
		ng = sf.ng
	}
	n, front := ng, true
	if !(vec.Dot(d, ng) < 0.0) {
		n, front = vec.Vec3{X: -ng.X, Y: -ng.Y, Z: -ng.Z}, false
	}
	switch m.Kind {
	case scene.Diffuse:
		return w.shade(p, n, m.color)
	case scene.Textured:
		var u, v float64
		if sf.kind == scene.KindSphere {
			u = 0.5 + float64(ng.X*0.5)
			v = 0.5 + float64(ng.Y*0.5)
		} else {
			_, bu, bv, _ := geom.HitTriangle(o, d, sf.a, sf.e1, sf.e2, geom.TMIN, geom.TMAX)
			if sf.uv < 0 {
				u, v = bu, bv
			} else {
				uvs := &w.sc.UVs[sf.uv]
				bw := (1.0 - bu) - bv
				u = float64(float64(uvs[0][0]*bw)+float64(uvs[1][0]*bu)) + float64(uvs[2][0]*bv)
				v = float64(float64(uvs[0][1]*bw)+float64(uvs[1][1]*bu)) + float64(uvs[2][1]*bv)
			}
		}
		return w.shade(p, n, texel(m.Tex, u, v))
	}
	if k == 0 {
		return Color{}
	}
	if m.Kind == scene.Mirror {
		r := reflect(d, n)
		w.secondary++
		c := w.trace(offset(p, n, Offset), r, k-1)
		return Color{m.color[0] * c[0], m.color[1] * c[1], m.color[2] * c[2]}
	}
	// glass
	eta := m.IOR
	if front {
		eta = 1.0 / m.IOR
	}
	cosi := -vec.Dot(d, n)
	kk := 1.0 - float64(float64(eta*eta)*(1.0-float64(cosi*cosi)))
	w.secondary++
	if kk < 0.0 {
		return w.trace(offset(p, n, Offset), reflect(d, n), k-1)
	}
	sk := math.Sqrt(kk)
	f := float64(eta*cosi) - sk
	dir := vec.Normalize(vec.Vec3{
		X: float64(d.X*eta) + float64(n.X*f),
		Y: float64(d.Y*eta) + float64(n.Y*f),
		Z: float64(d.Z*eta) + float64(n.Z*f),
	})
	return w.trace(offset(p, n, -Offset), dir, k-1)
}

func (w *worker) shade(p, n vec.Vec3, alb Color) Color {
	amb := w.amb
	acc := Color{
		float64(float64(alb[0]*amb[0]) * ambientGain),
		float64(float64(alb[1]*amb[1]) * ambientGain),
		float64(float64(alb[2]*amb[2]) * ambientGain),
	}
	so := offset(p, n, Offset)
	for li := range w.lights {
		lt := &w.lights[li]
		L := vec.Sub(lt.Pos, p)
		dist2 := vec.Dot(L, L)
		dist := math.Sqrt(dist2)
		if dist == 0.0 {
			continue
		}
		l := vec.Vec3{X: L.X / dist, Y: L.Y / dist, Z: L.Z / dist}
		ndl := vec.Dot(n, l)
		if ndl <= 0.0 {
			continue
		}
		w.shadow++
		if id, _ := w.tr.ClosestLim(so, l, dist); id >= 0 {
			continue
		}
		f := ndl / dist2
		acc[0] = acc[0] + float64(alb[0]*float64(lt.Intensity[0]*f))
		acc[1] = acc[1] + float64(alb[1]*float64(lt.Intensity[1]*f))
		acc[2] = acc[2] + float64(alb[2]*float64(lt.Intensity[2]*f))
	}
	return acc
}
