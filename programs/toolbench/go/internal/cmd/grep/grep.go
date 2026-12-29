// Package grep implements grep [-Fvcn] PATTERN [FILE] (spec/m1.md):
// literal substring search.
package grep

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	invert, count, number := false, false, false
	p := opts.New(args, "Fvcn")
	for p.Next() {
		switch p.Letter {
		case 'v':
			invert = true
		case 'c':
			count = true
		case 'n':
			number = true
		}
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
	pat := []byte(ops[0])
	op := "-"
	if len(ops) == 2 {
		op = ops[1]
	}
	f, err := stream.Open(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	defer stream.Close(f)
	var lineno, selected uint64
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		lineno++
		body := bytes.TrimSuffix(line, []byte{'\n'})
		if bytes.Contains(body, pat) == invert {
			continue
		}
		selected++
		if count {
			continue
		}
		if number {
			stream.WriteUint(lineno)
			stream.WriteByte(':')
		}
		stream.Write(body)
		stream.WriteByte('\n')
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	if count {
		stream.WriteUint(selected)
		stream.WriteByte('\n')
	}
	if selected == 0 {
		return 1
	}
	return 0
}
