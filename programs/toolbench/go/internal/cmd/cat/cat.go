// Package cat implements cat [FILE]... (spec/m1.md).
package cat

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	status := 0
	buf := make([]byte, stream.BufSize)
	for _, op := range ops {
		f, err := stream.Open(op)
		if err == nil {
			err = stream.Copy(f, buf)
			stream.Close(f)
		}
		if err != nil {
			diag.FileError(op, err)
			status = 2
		}
	}
	return status
}
