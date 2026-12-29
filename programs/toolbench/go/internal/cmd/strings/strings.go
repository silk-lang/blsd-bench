// Package strings implements strings [-n MIN] [FILE] (spec/standard.md).
package strings

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func printable(c byte) bool { return c >= 0x20 && c <= 0x7E || c == '\t' }

func Main(args []string) int {
	nArg, hasN := "", false
	p := opts.New(args, "n:")
	for p.Next() {
		nArg, hasN = p.Arg, true
	}
	if p.Failed() {
		return 2
	}
	least := int64(4)
	if hasN {
		v, ok := numconv.ParsePositive(nArg)
		if !ok {
			return diag.InvalidNumber(nArg)
		}
		least = v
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
	var run []byte // printable bytes carried over from earlier blocks
	end := func() {
		if int64(len(run)) >= least {
			stream.Write(run)
			stream.WriteByte('\n')
		}
		run = run[:0]
	}
	buf := make([]byte, stream.BufSize)
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			break
		}
		start := 0
		for i, c := range buf[:n] {
			if !printable(c) {
				run = append(run, buf[start:i]...)
				end()
				start = i + 1
			}
		}
		run = append(run, buf[start:n]...)
	}
	end()
	return 0
}
