// Package cp implements cp [-r] [-p] SRC... DEST (spec/full.md).
package cp

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	c := &fsx.Copier{}
	p := opts.New(args, "rp")
	for p.Next() {
		if p.Letter == 'r' {
			c.Recursive = true
		} else {
			c.Preserve = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	dest := ops[len(ops)-1]
	pairs, ok := fsx.Destinations(ops[:len(ops)-1], dest)
	if !ok {
		diag.FileError(dest, syscall.ENOTDIR)
		return 2
	}
	for _, pr := range pairs {
		c.Copy(pr.Src, pr.Dst)
	}
	if c.Failed {
		return 2
	}
	return 0
}
