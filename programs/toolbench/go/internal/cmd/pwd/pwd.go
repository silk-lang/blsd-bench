// Package pwd implements pwd (spec/full.md).
package pwd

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
	if ops := p.Operands(); len(ops) > 0 {
		return diag.ExtraOperand(ops[0])
	}
	wd, err := fsx.Getwd()
	if err != nil {
		diag.FileError(".", err)
		return 2
	}
	stream.WriteString(wd + "\n")
	return 0
}
