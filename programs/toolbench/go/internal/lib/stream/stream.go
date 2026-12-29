// Package stream opens inputs, reads them, and buffers standard output.
package stream

import (
	"io"
	"os"
	"slices"
	"strconv"

	"toolb/internal/lib/diag"
)

// BufSize is the read and output buffer size.
const BufSize = 64 << 10

// Output goes to os.Stdout so that a broken pipe on fd 1 raises SIGPIPE
// with the default disposition (spec/m1.md 1.4).
var out = make([]byte, 0, BufSize)

func drain(p []byte) {
	if _, err := os.Stdout.Write(p); err != nil {
		diag.Print("write error")
		os.Exit(2)
	}
}

// Flush writes the buffered output.
func Flush() {
	if len(out) > 0 {
		drain(out)
		out = out[:0]
	}
}

// Write appends p to standard output.
func Write(p []byte) {
	if len(out)+len(p) > BufSize {
		Flush()
		if len(p) >= BufSize {
			drain(p)
			return
		}
	}
	out = append(out, p...)
}

// WriteString appends s to standard output.
func WriteString(s string) {
	if len(out)+len(s) > BufSize {
		Flush()
		if len(s) >= BufSize {
			drain([]byte(s))
			return
		}
	}
	out = append(out, s...)
}

// WriteByte appends one byte to standard output.
func WriteByte(c byte) {
	if len(out) == BufSize {
		Flush()
	}
	out = append(out, c)
}

// WriteUint appends the decimal digits of v to standard output.
func WriteUint(v uint64) {
	if len(out)+20 > BufSize {
		Flush()
	}
	out = strconv.AppendUint(out, v, 10)
}

// WriteRepeat writes n copies of byte c.
func WriteRepeat(c byte, n int64) {
	for ; n > 0; n-- {
		WriteByte(c)
	}
}

// WriteUintPadded writes v right-aligned in width columns (wider numbers
// in full), like printf("%*d").
func WriteUintPadded(v uint64, width int64) {
	var tmp [20]byte
	digits := strconv.AppendUint(tmp[:0], v, 10)
	WriteRepeat(' ', width-int64(len(digits)))
	Write(digits)
}

// Open opens an input operand; "-" is standard input.
func Open(operand string) (*os.File, error) {
	if operand == "-" {
		return os.Stdin, nil
	}
	return os.Open(operand)
}

// Close closes an input from Open (standard input stays open).
func Close(f *os.File) {
	if f != os.Stdin {
		f.Close()
	}
}

// Read reads up to len(buf) bytes; n == 0 with a nil error is end of input.
func Read(f *os.File, buf []byte) (int, error) {
	n, err := f.Read(buf)
	if err == io.EOF {
		err = nil
	}
	return n, err
}

// ReadAll reads f to its end.
func ReadAll(f *os.File) ([]byte, error) {
	data := make([]byte, 0, BufSize)
	for {
		data = slices.Grow(data, BufSize/2)
		n, err := Read(f, data[len(data):cap(data)])
		data = data[:len(data)+n]
		if err != nil {
			return data, err
		}
		if n == 0 {
			return data, nil
		}
	}
}

// Copy copies f to standard output using buf.
func Copy(f *os.File, buf []byte) error {
	for {
		n, err := Read(f, buf)
		if err != nil {
			return err
		}
		if n == 0 {
			return nil
		}
		Write(buf[:n])
	}
}

// ReadFile reads a whole input operand ("-" is standard input).
func ReadFile(operand string) ([]byte, error) {
	f, err := Open(operand)
	if err != nil {
		return nil, err
	}
	defer Close(f)
	return ReadAll(f)
}

// ReadBlocks calls fn with consecutive size-byte blocks of f; the last
// block may be shorter. The block is only valid during the call.
func ReadBlocks(f *os.File, size int, fn func(block []byte)) error {
	buf := make([]byte, max(BufSize/size, 1)*size)
	have := 0
	for {
		n, err := Read(f, buf[have:])
		if err != nil {
			return err
		}
		have += n
		if n == 0 || have == len(buf) {
			whole := have - have%size
			for k := 0; k < whole; k += size {
				fn(buf[k : k+size])
			}
			if n == 0 {
				if have > whole {
					fn(buf[whole:have])
				}
				return nil
			}
			have = copy(buf, buf[whole:have])
		}
	}
}

// Create creates or truncates a file for writing with mode 0666 before
// the umask.
func Create(name string) (*os.File, error) {
	return os.OpenFile(name, os.O_WRONLY|os.O_CREATE|os.O_TRUNC, 0o666)
}

// WriteFile writes data to a file made by Create.
func WriteFile(name string, data []byte) error {
	f, err := Create(name)
	if err != nil {
		return err
	}
	_, err = f.Write(data)
	if cerr := f.Close(); err == nil {
		err = cerr
	}
	return err
}

// Wrapper writes encoded text to standard output with an LF after every
// Cols characters (never if Cols is 0); End terminates non-empty output.
type Wrapper struct {
	Cols, col int64
	any       bool
}

// Write writes the next piece of text.
func (w *Wrapper) Write(text []byte) {
	if len(text) > 0 {
		w.any = true
	}
	if w.Cols == 0 {
		Write(text)
		return
	}
	for len(text) > 0 {
		k := min(int64(len(text)), w.Cols-w.col)
		Write(text[:k])
		text = text[k:]
		if w.col += k; w.col == w.Cols {
			WriteByte('\n')
			w.col = 0
		}
	}
}

// End finishes the output with LF unless it is empty or already ends
// with one.
func (w *Wrapper) End() {
	if w.any && (w.Cols == 0 || w.col > 0) {
		WriteByte('\n')
	}
}
