// Package comm implements comm [-123] FILE1 FILE2 (spec/standard.md).
package comm

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	show := [3]bool{true, true, true}
	p := opts.New(args, "123")
	for p.Next() {
		show[p.Letter-'1'] = false
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	var files [2][][]byte
	for k, op := range ops {
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		files[k] = lines.Contents(data)
	}
	emit := func(col int, line []byte) {
		if !show[col] {
			return
		}
		for k := 0; k < col; k++ {
			if show[k] {
				stream.WriteByte('\t')
			}
		}
		stream.Write(line)
		stream.WriteByte('\n')
	}
	a, b := files[0], files[1]
	for len(a) > 0 && len(b) > 0 {
		switch c := bytes.Compare(a[0], b[0]); {
		case c < 0:
			emit(0, a[0])
			a = a[1:]
		case c > 0:
			emit(1, b[0])
			b = b[1:]
		default:
			emit(2, a[0])
			a, b = a[1:], b[1:]
		}
	}
	for _, l := range a {
		emit(0, l)
	}
	for _, l := range b {
		emit(1, l)
	}
	return 0
}
