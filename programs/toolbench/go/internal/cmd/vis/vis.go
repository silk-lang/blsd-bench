// Package vis implements vis [-o] [FILE] (spec/full.md).
package vis

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

var cStyle = map[byte]byte{0x07: 'a', 0x08: 'b', 0x0C: 'f', 0x0B: 'v', 0x0D: 'r'}

func Main(args []string) int {
	octal := false
	p := opts.New(args, "o")
	for p.Next() {
		octal = true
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
	out := make([]byte, 0, 4*stream.BufSize)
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
			switch e, isC := cStyle[c]; {
			case c == '\\':
				out = append(out, '\\', '\\')
			case c >= 0x20 && c <= 0x7E || c == '\t' || c == '\n':
				out = append(out, c)
			case isC && !octal:
				out = append(out, '\\', e)
			default:
				out = append(out, '\\', '0'+c>>6, '0'+c>>3&7, '0'+c&7)
			}
		}
		stream.Write(out)
	}
}
