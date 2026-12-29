package cli

import (
	"unsafe"

	"imgb/internal/diag"
	"imgb/internal/view"
)

const (
	guardIn   = 0x5A
	guardOut  = 0xA5
	guardTail = 64
)

type guarded struct {
	base []byte // from the 64-byte boundary to the end of the tail
	off  int    // first pixel offset in base
	v    view.View
	name string
	fill byte
}

// alloc hands out image buffers with the run's layout, the first pixel on
// a 64-byte boundary (spec/m2.md): contiguous (and, as every Go
// allocation, zeroed) normally; with --test-layout, the first pixel off
// bytes after the boundary, pad extra bytes per row and a 64-byte tail,
// every non-pixel byte set to the guard value.
type alloc struct {
	layout   bool
	off, pad int
	bufs     []guarded
}

func (a *alloc) view(w, h int, name string, fill byte) view.View {
	if !a.layout {
		n := w * h * 4
		raw := make([]byte, n+63)
		skip := int((64 - uintptr(unsafe.Pointer(&raw[0]))%64) % 64)
		return view.View{Data: raw[skip : skip+n : skip+n], Width: w, Height: h, Stride: w * 4}
	}
	stride := w*4 + a.pad
	n := a.off + stride*h + guardTail
	raw := make([]byte, n+63)
	// The address is read only to find the 64-byte boundary; Go's heap
	// does not move objects, and raw stays referenced through base.
	skip := int((64 - uintptr(unsafe.Pointer(&raw[0]))%64) % 64)
	base := raw[skip : skip+n : skip+n]
	for i := range base {
		base[i] = fill
	}
	v := view.View{Data: base[a.off:], Width: w, Height: h, Stride: stride}
	a.bufs = append(a.bufs, guarded{base: base, off: a.off, v: v, name: name, fill: fill})
	return v
}

// check verifies every guard byte of every buffer, in allocation order.
func (a *alloc) check() int {
	for _, b := range a.bufs {
		rb := b.v.Width * 4
		end := b.off + b.v.Stride*b.v.Height
		for k, c := range b.base {
			pixel := k >= b.off && k < end && (k-b.off)%b.v.Stride < rb
			if !pixel && c != b.fill {
				return diag.Guard(b.name, k)
			}
		}
	}
	return 0
}

// alignedU16 returns n zeroed uint16 values starting on a 64-byte boundary
// (the blur temporary; spec/m2.md).
func alignedU16(n int) []uint16 {
	raw := make([]uint16, n+32)
	skip := int((64-uintptr(unsafe.Pointer(&raw[0]))%64)%64) / 2
	return raw[skip : skip+n : skip+n]
}
