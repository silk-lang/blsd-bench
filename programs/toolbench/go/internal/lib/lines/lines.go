// Package lines iterates over the lines of an input of any line length.
package lines

import (
	"bytes"
	"os"

	"toolb/internal/lib/stream"
)

// Reader yields lines; a line keeps its LF, the last one may lack it.
type Reader struct {
	f          *os.File
	buf        []byte
	start, end int
	eof        bool
	Err        error // the read error that ended iteration, if any
}

// New returns a line reader over f.
func New(f *os.File) *Reader {
	return &Reader{f: f, buf: make([]byte, stream.BufSize)}
}

// Next returns the next line, valid until the following call, or false at
// end of input or on a read error (r.Err).
func (r *Reader) Next() ([]byte, bool) {
	scan := r.start
	for {
		if i := bytes.IndexByte(r.buf[scan:r.end], '\n'); i >= 0 {
			line := r.buf[r.start : scan+i+1]
			r.start = scan + i + 1
			return line, true
		}
		if r.eof {
			if r.start < r.end {
				line := r.buf[r.start:r.end]
				r.start = r.end
				return line, true
			}
			return nil, false
		}
		// Make room: move the partial line to the front, grow if full.
		if r.start > 0 {
			r.end = copy(r.buf, r.buf[r.start:r.end])
			r.start = 0
		}
		if r.end == len(r.buf) {
			r.buf = append(r.buf, make([]byte, len(r.buf))...)
		}
		scan = r.end
		n, err := stream.Read(r.f, r.buf[r.end:])
		if err != nil {
			r.Err = err
			return nil, false
		}
		if n == 0 {
			r.eof = true
		}
		r.end += n
	}
}

// Content returns line without its terminating LF.
func Content(line []byte) []byte {
	if n := len(line); n > 0 && line[n-1] == '\n' {
		return line[:n-1]
	}
	return line
}

// Contents splits data into line contents (terminators removed).
func Contents(data []byte) [][]byte {
	var out [][]byte
	for len(data) > 0 {
		i := bytes.IndexByte(data, '\n')
		if i < 0 {
			out = append(out, data)
			break
		}
		out = append(out, data[:i])
		data = data[i+1:]
	}
	return out
}
