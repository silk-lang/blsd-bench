// Package view is the shared image-view API: interleaved RGBA8 over a byte
// slice, Stride bytes per row (spec/m2.md section 2).
package view

// View is an image of Width x Height pixels; row y starts at Data[y*Stride]
// and holds Width*4 bytes. Data starts at the first pixel.
type View struct {
	Data   []byte
	Width  int
	Height int
	Stride int
}

// Row returns the Width*4 pixel bytes of row y.
func (v *View) Row(y int) []byte {
	o := y * v.Stride
	return v.Data[o : o+v.Width*4]
}

// Contiguous reports whether the rows have no padding.
func (v *View) Contiguous() bool { return v.Stride == v.Width*4 }

// Tap is one resize tap pair for an output coordinate (spec/m2.md).
type Tap struct {
	I0, I1, W0, W1 uint32
}
