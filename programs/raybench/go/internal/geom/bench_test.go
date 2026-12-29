package geom

import (
	"os"
	"testing"

	"raybench/internal/rayio"
	"raybench/internal/scene"
)

// BenchmarkTrace traces RB_BENCH_RAYS through RB_BENCH_SCENE when both are set.
func BenchmarkTrace(b *testing.B) {
	sp, rp := os.Getenv("RB_BENCH_SCENE"), os.Getenv("RB_BENCH_RAYS")
	if sp == "" || rp == "" {
		b.Skip("set RB_BENCH_SCENE and RB_BENCH_RAYS")
	}
	data, _ := os.ReadFile(sp)
	sc, err := scene.Parse(data, sp, os.ReadFile)
	if err != nil {
		b.Fatal(err)
	}
	rd, _ := os.ReadFile(rp)
	rays, err := rayio.Parse(rd)
	if err != nil {
		b.Fatal(err)
	}
	bv := Build(sc.Prims)
	tr := NewTracer(bv, NewGeometry(sc.Prims, bv.Order))
	n := len(rays) / 6
	b.ResetTimer()
	for it := 0; it < b.N; it++ {
		for i := 0; i < n; i++ {
			o, d := rayio.Ray(rays, i)
			tr.Closest(o, d)
		}
	}
}
