package sampling

import (
	"encoding/json"
	"os"
	"strconv"
	"testing"
)

const fixtures = "../../../../fixtures/m3/"

func TestSamplingVectors(t *testing.T) {
	data, err := os.ReadFile(fixtures + "sampling.json")
	if err != nil {
		t.Skip("no sampling.json")
	}
	var vs []struct {
		Seed, Pixel, Sample, Dim uint64
		U64, F64                 string
	}
	if err := json.Unmarshal(data, &vs); err != nil {
		t.Fatal(err)
	}
	for _, v := range vs {
		u := RandU64(v.Seed, v.Pixel, v.Sample, v.Dim)
		want, _ := strconv.ParseUint(v.U64, 16, 64)
		if u != want {
			t.Errorf("%+v: u64 %016x", v, u)
		}
		f := Rand01(v.Seed, v.Pixel, v.Sample, v.Dim)
		wf, err := strconv.ParseFloat(v.F64, 64)
		if err != nil || f != wf {
			t.Errorf("%+v: f64 %x", v, f)
		}
	}
	if len(vs) == 0 {
		t.Fatal("no vectors")
	}
}
