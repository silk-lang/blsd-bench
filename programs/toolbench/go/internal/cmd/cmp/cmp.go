// Package cmp implements cmp [-s] FILE1 [FILE2] (spec/small.md).
package cmp

import (
	"bytes"
	"os"
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// input is one side of the comparison with its read buffer.
type input struct {
	f    *os.File
	buf  []byte
	p, n int
	eof  bool
}

// fill reads more when the buffer is used up; it is a no-op at EOF.
func (in *input) fill() error {
	if in.p < in.n || in.eof {
		return nil
	}
	n, err := stream.Read(in.f, in.buf)
	in.p, in.n = 0, n
	in.eof = n == 0 && err == nil
	return err
}

func (in *input) avail() []byte { return in.buf[in.p:in.n] }

func Main(args []string) int {
	silent := false
	p := opts.New(args, "s")
	for p.Next() {
		silent = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	aOp, bOp := ops[0], "-"
	if len(ops) == 2 {
		bOp = ops[1]
	}
	// FILE1 is opened and its first block read before FILE2 is opened, so
	// errors are reported in operand order.
	a := &input{buf: make([]byte, stream.BufSize)}
	b := &input{buf: make([]byte, stream.BufSize)}
	var err error
	if a.f, err = stream.Open(aOp); err != nil {
		diag.FileError(aOp, err)
		return 2
	}
	defer stream.Close(a.f)
	if err = a.fill(); err != nil {
		diag.FileError(aOp, err)
		return 2
	}
	if aOp == "-" && bOp == "-" {
		// Standard input read again is at its end: FILE2 is empty.
		empty := a.n == 0
		for !a.eof {
			a.p = a.n
			if err = a.fill(); err != nil {
				diag.FileError(aOp, err)
				return 2
			}
		}
		if empty {
			return 0
		}
		return eof(silent, bOp, 0, 0)
	}
	if b.f, err = stream.Open(bOp); err != nil {
		diag.FileError(bOp, err)
		return 2
	}
	defer stream.Close(b.f)
	var offset, lfs int64 // bytes compared equal and LFs among them
	for {
		if err = a.fill(); err != nil {
			diag.FileError(aOp, err)
			return 2
		}
		if err = b.fill(); err != nil {
			diag.FileError(bOp, err)
			return 2
		}
		x, y := a.avail(), b.avail()
		if len(x) == 0 || len(y) == 0 {
			break
		}
		m := min(len(x), len(y))
		x, y = x[:m], y[:m]
		if !bytes.Equal(x, y) {
			i := 0
			for x[i] == y[i] {
				i++
			}
			if !silent {
				stream.WriteString(aOp + " " + bOp + " differ: char ")
				stream.WriteUint(uint64(offset) + uint64(i) + 1)
				stream.WriteString(", line ")
				stream.WriteUint(uint64(lfs) + uint64(bytes.Count(x[:i], []byte{'\n'})) + 1)
				stream.WriteByte('\n')
			}
			return 1
		}
		offset += int64(m)
		lfs += int64(bytes.Count(x, []byte{'\n'}))
		a.p += m
		b.p += m
	}
	if a.eof && b.eof {
		return 0
	}
	short := aOp
	if b.eof {
		short = bOp
	}
	return eof(silent, short, offset, lfs)
}

// eof reports that input name ended after n bytes holding lfs LFs.
func eof(silent bool, name string, n, lfs int64) int {
	if !silent {
		diag.Print("EOF on " + name + " after byte " + strconv.FormatInt(n, 10) +
			", line " + strconv.FormatInt(lfs+1, 10))
	}
	return 1
}
