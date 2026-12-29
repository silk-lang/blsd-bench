// Package rev implements rev [FILE] (spec/small.md).
package rev

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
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
	var tmp []byte
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		tmp = tmp[:0]
		for i := len(content) - 1; i >= 0; i-- {
			tmp = append(tmp, content[i])
		}
		stream.Write(tmp)
		stream.Write(line[len(content):])
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}
