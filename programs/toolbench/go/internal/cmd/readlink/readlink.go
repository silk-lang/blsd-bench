// Package readlink implements readlink PATH... (spec/standard.md).
package readlink

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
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
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, op := range ops {
		target, err := fsx.Readlink(op)
		if err != nil {
			status = 1 // not a link or unreadable: no diagnostic
			continue
		}
		stream.WriteString(target)
		stream.WriteByte('\n')
	}
	return status
}
