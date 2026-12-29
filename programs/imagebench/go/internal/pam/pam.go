// Package pam reads and writes the frozen PAM subset (spec/m1.md section 1).
package pam

import (
	"os"
	"strconv"

	"imgb/internal/diag"
	"imgb/internal/view"
)

// Limits (spec/m1.md section 1).
const (
	MaxDim  = 16384
	MaxArea = 64000000
)

// Image is a file as read plus the view of its pixels inside it.
type Image struct {
	File []byte
	View view.View
}

func match(d []byte, pos *int, lit string) bool {
	if len(d)-*pos < len(lit) || string(d[*pos:*pos+len(lit)]) != lit {
		return false
	}
	*pos += len(lit)
	return true
}

// value parses "0" or 1..9 digits without a leading zero, then LF.
func value(d []byte, pos *int, out *int) bool {
	p, start, v := *pos, *pos, 0
	for p < len(d) && d[p] >= '0' && d[p] <= '9' {
		if p-start >= 9 {
			return false
		}
		v = v*10 + int(d[p]-'0')
		p++
	}
	nd := p - start
	if nd == 0 || p >= len(d) || d[p] != '\n' {
		return false
	}
	if nd > 1 && d[start] == '0' {
		return false
	}
	*out = v
	*pos = p + 1
	return true
}

// parse returns "" if valid, else the spec message.
func parse(d []byte, w, h, off *int) string {
	pos := 0
	if !match(d, &pos, "P7\n") {
		return "not a PAM file"
	}
	if !match(d, &pos, "WIDTH ") || !value(d, &pos, w) {
		return "unsupported header"
	}
	if !match(d, &pos, "HEIGHT ") || !value(d, &pos, h) {
		return "unsupported header"
	}
	if !match(d, &pos, "DEPTH 4\n") || !match(d, &pos, "MAXVAL 255\n") ||
		!match(d, &pos, "TUPLTYPE RGB_ALPHA\n") || !match(d, &pos, "ENDHDR\n") {
		return "unsupported header"
	}
	if *w == 0 || *w > MaxDim || *h == 0 || *h > MaxDim {
		return "dimension out of range"
	}
	if int64(*w)*int64(*h) > MaxArea {
		return "image too large"
	}
	n := int64(*w) * int64(*h) * 4
	r := int64(len(d) - pos)
	if r < n {
		return "truncated pixel data"
	}
	if r > n {
		return "trailing data"
	}
	*off = pos
	return ""
}

// Read reads and validates path. On failure it writes the diagnostic and
// returns the exit code, else 0.
func Read(path string, out *Image) int {
	data, err := os.ReadFile(path)
	if err != nil {
		return diag.IO(path, "cannot read")
	}
	var w, h, off int
	if msg := parse(data, &w, &h, &off); msg != "" {
		return diag.Input(path, msg)
	}
	out.File = data
	out.View = view.View{Data: data[off:], Width: w, Height: h, Stride: w * 4}
	return 0
}

// WriteAll creates or truncates path and writes the parts in order.
func WriteAll(path string, parts ...[]byte) int {
	f, err := os.OpenFile(path, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o644)
	if err != nil {
		return diag.IO(path, "cannot write")
	}
	for _, p := range parts {
		if _, err := f.Write(p); err != nil {
			_ = f.Close()
			return diag.IO(path, "cannot write")
		}
	}
	if err := f.Close(); err != nil {
		return diag.IO(path, "cannot write")
	}
	return 0
}

// Header returns the canonical header for a w x h image.
func Header(w, h int) []byte {
	b := make([]byte, 0, 96)
	b = append(b, "P7\nWIDTH "...)
	b = strconv.AppendInt(b, int64(w), 10)
	b = append(b, "\nHEIGHT "...)
	b = strconv.AppendInt(b, int64(h), 10)
	b = append(b, "\nDEPTH 4\nMAXVAL 255\nTUPLTYPE RGB_ALPHA\nENDHDR\n"...)
	return b
}

// Write writes a contiguous view (Stride == Width*4) as a PAM file.
func Write(path string, v *view.View) int {
	return WriteAll(path, Header(v.Width, v.Height), v.Data[:v.Width*v.Height*4])
}
