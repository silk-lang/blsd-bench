// Package head implements head [-n COUNT] [FILE] (spec/m1.md).
package head

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	nArg := "10"
	p := opts.New(args, "n:")
	for p.Next() {
		nArg = p.Arg
	}
	if p.Failed() {
		return 2
	}
	count, ok := numconv.ParseCount(nArg)
	if !ok {
		return diag.InvalidNumber(nArg)
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	f, err := stream.Open(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	defer stream.Close(f)
	if count == 0 {
		return 0
	}
	r := lines.New(f)
	for k := int64(0); k < count; k++ {
		line, ok := r.Next()
		if !ok {
			break
		}
		stream.Write(line)
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}
