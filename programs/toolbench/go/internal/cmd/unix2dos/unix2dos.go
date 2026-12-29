// Package unix2dos implements unix2dos [FILE] (spec/full.md): an LF not
// preceded by CR becomes CR LF.
package unix2dos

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
	buf := make([]byte, stream.BufSize)
	out := make([]byte, 0, 2*stream.BufSize)
	prev := byte(0)
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			return 0
		}
		out = out[:0]
		for _, c := range buf[:n] {
			if c == '\n' && prev != '\r' {
				out = append(out, '\r')
			}
			out = append(out, c)
			prev = c
		}
		stream.Write(out)
	}
}
