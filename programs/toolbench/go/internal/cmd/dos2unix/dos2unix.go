// Package dos2unix implements dos2unix [FILE] (spec/full.md): CR LF
// becomes LF.
package dos2unix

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
	out := make([]byte, 0, stream.BufSize)
	pendingCR := false // a CR at the end of the previous block
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			break
		}
		out = out[:0]
		for _, c := range buf[:n] {
			if pendingCR && c != '\n' {
				out = append(out, '\r')
			}
			pendingCR = c == '\r'
			if !pendingCR {
				out = append(out, c)
			}
		}
		stream.Write(out)
	}
	if pendingCR {
		stream.WriteByte('\r')
	}
	return 0
}
