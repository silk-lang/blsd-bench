// Package link implements link FILE1 FILE2 (spec/full.md).
package link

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
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	if err := syscall.Link(ops[0], ops[1]); err != nil {
		name := ops[0]
		if err == syscall.EEXIST {
			name = ops[1]
		}
		diag.FileError(name, err)
		return 2
	}
	return 0
}
