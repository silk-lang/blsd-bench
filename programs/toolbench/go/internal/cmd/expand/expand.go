// Package expand implements expand [-t N] [FILE] (spec/small.md).
package expand

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	tArg, hasT := "", false
	p := opts.New(args, "t:")
	for p.Next() {
		tArg, hasT = p.Arg, true
	}
	if p.Failed() {
		return 2
	}
	n := int64(8)
	if hasT {
		v, ok := numconv.ParsePositive(tArg)
		if !ok {
			return diag.InvalidNumber(tArg)
		}
		n = v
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
	var col int64
	buf := make([]byte, stream.BufSize)
	for {
		k, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if k == 0 {
			return 0
		}
		start := 0 // pending run of bytes copied unchanged
		for i, c := range buf[:k] {
			switch c {
			case '\t':
				stream.Write(buf[start:i])
				start = i + 1
				pad := n - col%n
				stream.WriteRepeat(' ', pad)
				col += pad
			case '\n':
				col = 0
			default:
				col++
			}
		}
		stream.Write(buf[start:k])
	}
}
