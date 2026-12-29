package rayio

import (
	"encoding/binary"
	"math"
	"testing"
)

func stream(vals ...float64) []byte {
	b := append([]byte("RBRAYS1\n"), make([]byte, 8)...)
	binary.LittleEndian.PutUint64(b[8:], uint64(len(vals)/6))
	for _, v := range vals {
		b = binary.LittleEndian.AppendUint64(b, math.Float64bits(v))
	}
	return b
}

func TestParse(t *testing.T) {
	r, err := Parse(stream(1, 2, 3, 0, 0, -1))
	if err != nil || len(r) != 6 || r[5] != -1 {
		t.Fatalf("%v %v", r, err)
	}
	cases := map[string][]byte{
		"short":    []byte("RBRAYS1\n"),
		"magic":    append([]byte("RBRAYS2\n"), make([]byte, 8)...),
		"trailing": append(stream(1, 2, 3, 0, 0, -1), 0),
		"nan":      stream(math.NaN(), 0, 0, 0, 0, 1),
		"inf":      stream(0, 0, 0, math.Inf(-1), 0, 1),
		"zero":     stream(0, 0, 0, 0, math.Copysign(0, -1), 0),
	}
	for name, b := range cases {
		if _, err := Parse(b); err == nil {
			t.Errorf("%s: want error", name)
		}
	}
	huge := stream()
	binary.LittleEndian.PutUint64(huge[8:], 1<<62)
	if _, err := Parse(huge); err != ErrSize {
		t.Error("huge count")
	}
}

func TestHits(t *testing.T) {
	b := HitsBuffer(2)
	PutHit(b, 0, -1, 1e30)
	PutHit(b, 1, 7, 2.5)
	if string(b[:8]) != "RBHITS1\n" || binary.LittleEndian.Uint64(b[8:]) != 2 ||
		binary.LittleEndian.Uint64(b[16:]) != ^uint64(0) || binary.LittleEndian.Uint64(b[24:]) != 0 ||
		binary.LittleEndian.Uint64(b[32:]) != 7 || math.Float64frombits(binary.LittleEndian.Uint64(b[40:])) != 2.5 {
		t.Error("bad hits")
	}
}
