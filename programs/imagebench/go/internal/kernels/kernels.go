// Package kernels holds the portable kernels (spec/m2.md section 2):
// ordinary loops over slices with Go's default bounds checks, one worker.
package kernels

import "imgb/internal/view"

// Luma coefficients (spec/m1.md section 3), defined once and used by Gray
// and Histogram.
const (
	GrayR uint32 = 77
	GrayG uint32 = 150
	GrayB uint32 = 29
)

func luma(r, g, b byte) uint32 {
	return (GrayR*uint32(r) + GrayG*uint32(g) + GrayB*uint32(b) + 128) >> 8
}

// Gray: R' = G' = B' = Y(R,G,B), A' = A.
func Gray(src, dst *view.View) {
	for y := 0; y < src.Height; y++ {
		s := src.Row(y)
		d := dst.Row(y)
		for x := 0; x < src.Width; x++ {
			i := 4 * x
			v := byte(luma(s[i], s[i+1], s[i+2]))
			d[i] = v
			d[i+1] = v
			d[i+2] = v
			d[i+3] = s[i+3]
		}
	}
}

// Composite blends fg over the opaque bg.
func Composite(bg, fg, dst *view.View) {
	for y := 0; y < bg.Height; y++ {
		b := bg.Row(y)
		f := fg.Row(y)
		d := dst.Row(y)
		for x := 0; x < bg.Width; x++ {
			i := 4 * x
			a := uint32(f[i+3])
			na := 255 - a
			d[i] = byte((uint32(f[i])*a + uint32(b[i])*na + 127) / 255)
			d[i+1] = byte((uint32(f[i+1])*a + uint32(b[i+1])*na + 127) / 255)
			d[i+2] = byte((uint32(f[i+2])*a + uint32(b[i+2])*na + 127) / 255)
			d[i+3] = 255
		}
	}
}

func clamp(v, n int) int {
	if v < 0 {
		return 0
	}
	if v >= n {
		return n - 1
	}
	return v
}

// Blur is the separable [1,4,6,4,1] blur. tmp holds Width*Height*4
// unsigned 16-bit horizontal sums, contiguous.
func Blur(src *view.View, tmp []uint16, dst *view.View) {
	w, h := src.Width, src.Height
	rw := w * 4
	for y := 0; y < h; y++ {
		s := src.Row(y)
		t := tmp[y*rw : y*rw+rw]
		for x := 0; x < w; x++ {
			x0, x1 := 4*clamp(x-2, w), 4*clamp(x-1, w)
			x3, x4 := 4*clamp(x+1, w), 4*clamp(x+2, w)
			i := 4 * x
			for c := 0; c < 4; c++ {
				t[i+c] = uint16(uint32(s[x0+c]) + 4*uint32(s[x1+c]) + 6*uint32(s[i+c]) +
					4*uint32(s[x3+c]) + uint32(s[x4+c]))
			}
		}
	}
	for y := 0; y < h; y++ {
		o0, o1, o3, o4 := clamp(y-2, h)*rw, clamp(y-1, h)*rw, clamp(y+1, h)*rw, clamp(y+2, h)*rw
		r0 := tmp[o0 : o0+rw]
		r1 := tmp[o1 : o1+rw]
		r2 := tmp[y*rw : y*rw+rw]
		r3 := tmp[o3 : o3+rw]
		r4 := tmp[o4 : o4+rw]
		d := dst.Row(y)
		for i := 0; i < rw; i++ {
			s := uint32(r0[i]) + 4*uint32(r1[i]) + 6*uint32(r2[i]) + 4*uint32(r3[i]) + uint32(r4[i])
			d[i] = byte((s + 128) >> 8)
		}
	}
}

// Histogram clears counts, then counts the luma of every pixel.
func Histogram(src *view.View, counts *[256]uint32) {
	for i := range counts {
		counts[i] = 0
	}
	for y := 0; y < src.Height; y++ {
		s := src.Row(y)
		for x := 0; x < src.Width; x++ {
			i := 4 * x
			counts[luma(s[i], s[i+1], s[i+2])]++
		}
	}
}

// Copy copies the pixels with one byte loop per row.
func Copy(src, dst *view.View) {
	for y := 0; y < src.Height; y++ {
		s := src.Row(y)
		d := dst.Row(y)
		for i := 0; i < len(s); i++ {
			d[i] = s[i]
		}
	}
}

func floorDiv(a, b int64) int64 {
	q := a / b
	if a%b != 0 && (a < 0) != (b < 0) {
		q--
	}
	return q
}

// ResizeTable fills t[0:d] with the taps for source length s.
func ResizeTable(s, d int, t []view.Tap) {
	hi := (int64(s) - 1) * 256
	for i := 0; i < d; i++ {
		q := floorDiv(((2*int64(i)+1)*int64(s)-int64(d))*256, 2*int64(d))
		if q < 0 {
			q = 0
		}
		if q > hi {
			q = hi
		}
		i0 := uint32(q / 256)
		i1 := i0 + 1
		if i1 > uint32(s-1) {
			i1 = uint32(s - 1)
		}
		w1 := uint32(q % 256)
		t[i] = view.Tap{I0: i0, I1: i1, W0: 256 - w1, W1: w1}
	}
}

// Resize is the bilinear pass over output pixels.
func Resize(src *view.View, xt, yt []view.Tap, dst *view.View) {
	for y := 0; y < dst.Height; y++ {
		ty := yt[y]
		s0 := src.Row(int(ty.I0))
		s1 := src.Row(int(ty.I1))
		wy0, wy1 := ty.W0, ty.W1
		d := dst.Row(y)
		for x := 0; x < dst.Width; x++ {
			tx := xt[x]
			a, b := 4*int(tx.I0), 4*int(tx.I1)
			w00, w01, w10, w11 := wy0*tx.W0, wy0*tx.W1, wy1*tx.W0, wy1*tx.W1
			for c := 0; c < 4; c++ {
				sum := w00*uint32(s0[a+c]) + w01*uint32(s0[b+c]) + w10*uint32(s1[a+c]) + w11*uint32(s1[b+c])
				d[4*x+c] = byte((sum + 32768) >> 16)
			}
		}
	}
}

// Transpose writes source pixel (x, y) to destination (y, x), 4 bytes per pixel.
func Transpose(src, dst *view.View) {
	for y := 0; y < src.Height; y++ {
		s := src.Row(y)
		for x := 0; x < src.Width; x++ {
			d := dst.Row(x)[4*y : 4*y+4]
			i := 4 * x
			d[0] = s[i]
			d[1] = s[i+1]
			d[2] = s[i+2]
			d[3] = s[i+3]
		}
	}
}
