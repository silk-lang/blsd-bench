// Package ppm encodes binary P6 images.
package ppm

import "strconv"

// Encode returns the P6 file bytes for an RGB buffer of width*height*3 bytes.
func Encode(width, height int, rgb []byte) []byte {
	out := make([]byte, 0, len(rgb)+32)
	out = append(out, "P6\n"...)
	out = strconv.AppendInt(out, int64(width), 10)
	out = append(out, ' ')
	out = strconv.AppendInt(out, int64(height), 10)
	out = append(out, "\n255\n"...)
	return append(out, rgb...)
}
