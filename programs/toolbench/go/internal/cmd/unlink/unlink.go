// Package unlink implements unlink FILE (spec/full.md).
package unlink

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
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
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	if err := syscall.Unlink(ops[0]); err != nil {
		diag.FileError(ops[0], err)
		return 2
	}
	return 0
}
