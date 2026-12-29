// Package rayio reads RBRAYS1 ray streams and writes RBHITS1 hit records.
package rayio

import (
	"encoding/binary"
	"errors"
	"io"
	"math"
	"os"

	"raybench/internal/vec"
)

// MaxRays is the largest accepted ray count.
const MaxRays = 100000000

var (
	raysMagic = []byte("RBRAYS1\n")
	hitsMagic = []byte("RBHITS1\n")
)

// ErrHeader etc. are the stream validation failures (parse errors at line 0).
var (
	ErrHeader  = errors.New("bad ray file header")
	ErrSize    = errors.New("bad ray file size")
	ErrFinite  = errors.New("non-finite ray")
	ErrZeroDir = errors.New("zero ray direction")
)

// ReadFile reads a ray file. A file too large to be valid is not read past
// its header; Parse then reports it with the right error.
func ReadFile(path string) ([]byte, error) {
	f, err := os.Open(path)
	if err != nil {
		return nil, err
	}
	defer f.Close()
	st, err := f.Stat()
	if err != nil {
		return nil, err
	}
	if st.Mode().IsRegular() && st.Size() > 16+48*MaxRays {
		buf := make([]byte, 16)
		n, err := io.ReadFull(f, buf)
		if err != nil && err != io.ErrUnexpectedEOF && err != io.EOF {
			return nil, err
		}
		// Too large: append one byte so the size check fails.
		return append(buf[:n], 0), nil
	}
	return io.ReadAll(f)
}

// Parse validates a ray stream and returns origins and directions as a flat
// slice of 6 values per ray.
func Parse(data []byte) ([]float64, error) {
	if len(data) < 16 || string(data[:8]) != string(raysMagic) {
		return nil, ErrHeader
	}
	n := binary.LittleEndian.Uint64(data[8:16])
	if n > MaxRays || uint64(len(data)) != 16+48*n {
		return nil, ErrSize
	}
	out := make([]float64, 6*n)
	for i := uint64(0); i < n; i++ {
		r := out[6*i : 6*i+6]
		for k := range r {
			v := math.Float64frombits(binary.LittleEndian.Uint64(data[16+48*i+8*uint64(k):]))
			if math.IsInf(v, 0) || math.IsNaN(v) {
				return nil, ErrFinite
			}
			r[k] = v
		}
		if r[3] == 0.0 && r[4] == 0.0 && r[5] == 0.0 {
			return nil, ErrZeroDir
		}
	}
	return out, nil
}

// Ray returns ray i of a parsed stream.
func Ray(rays []float64, i int) (o, d vec.Vec3) {
	r := rays[6*i : 6*i+6]
	return vec.Vec3{X: r[0], Y: r[1], Z: r[2]}, vec.Vec3{X: r[3], Y: r[4], Z: r[5]}
}

// HitsBuffer allocates an RBHITS1 buffer for n records.
func HitsBuffer(n int) []byte {
	buf := make([]byte, 16+16*n)
	copy(buf, hitsMagic)
	binary.LittleEndian.PutUint64(buf[8:], uint64(n))
	return buf
}

// PutHit stores record i; a miss (id < 0) is -1 with distance 0.0.
func PutHit(buf []byte, i int, id int, t float64) {
	p := buf[16+16*i:]
	if id < 0 {
		binary.LittleEndian.PutUint64(p, ^uint64(0))
		binary.LittleEndian.PutUint64(p[8:], 0)
		return
	}
	binary.LittleEndian.PutUint64(p, uint64(int64(id)))
	binary.LittleEndian.PutUint64(p[8:], math.Float64bits(t))
}
