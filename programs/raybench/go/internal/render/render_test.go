package render

import (
	"bytes"
	"os"
	"testing"

	"raybench/internal/scene"
)

const fixtures = "../../../../fixtures/m3/"

func loadCombined(t testing.TB) *scene.Scene {
	path := fixtures + "combined.ray"
	data, err := os.ReadFile(path)
	if err != nil {
		t.Skip("no combined.ray")
	}
	sc, err := scene.Parse(data, path, os.ReadFile)
	if err != nil {
		t.Fatal(err)
	}
	return sc
}

// TestWorkersIdentical renders with several worker counts (run with -race).
func TestWorkersIdentical(t *testing.T) {
	sc := loadCombined(t)
	want, _ := os.ReadFile(fixtures + "expected/combined_s4_d4_seed1729.ppm")
	var first []byte
	var firstSt Stats
	for _, w := range []int{1, 3, 4, 8} {
		img, st := Render(sc, Options{Workers: w, Spp: 4, Depth: 4, Seed: 1729})
		if !bytes.Equal(img, want[len(want)-len(img):]) {
			t.Errorf("workers %d: image differs from fixture", w)
		}
		var sum int64
		for _, n := range st.Tiles {
			sum += n
		}
		if len(st.Tiles) != w || sum != 6 {
			t.Errorf("workers %d: tiles %v", w, st.Tiles)
		}
		if first == nil {
			first, firstSt = img, st
		} else if st.Primary != firstSt.Primary || st.Shadow != firstSt.Shadow ||
			st.Secondary != firstSt.Secondary || st.Counters != firstSt.Counters {
			t.Errorf("workers %d: stats differ", w)
		}
	}
}

func TestPixelNoAlloc(t *testing.T) {
	sc := loadCombined(t)
	sh := newShared(sc)
	w := &worker{shared: sh, tr: newTracerFor(sh)}
	out := make([]byte, 3)
	w.pixel(out, 10, 10, 4, 6, 1) // warm the stack
	allocs := testing.AllocsPerRun(100, func() {
		for j := 0; j < sc.Height; j++ {
			for i := 0; i < sc.Width; i++ {
				w.pixel(out, i, j, 2, 6, 1)
			}
		}
	})
	if allocs != 0 {
		t.Errorf("%v allocations per image", allocs)
	}
}

func TestQuantize(t *testing.T) {
	cases := map[float64]byte{-1: 0, 0: 0, 0.5: 128, 1: 255, 2: 255, 1.0 / 510.0: 1, 0.0019: 0}
	for x, want := range cases {
		if got := Quantize(x); got != want {
			t.Errorf("Quantize(%v) = %d, want %d", x, got, want)
		}
	}
}
