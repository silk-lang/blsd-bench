// Package chmod implements chmod [-R] MODE PATH... (spec/full.md).
package chmod

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

type changer struct {
	mode   fsx.Mode
	status int
}

func (c *changer) change(path string, info fsx.Info) {
	if err := syscall.Chmod(path, c.mode.Apply(info.Mode, info.IsDir())); err != nil {
		diag.FileError(path, err)
		c.status = 2
	}
}

// below changes everything under dir in pre-order, skipping links.
func (c *changer) below(dir string) {
	names, err := fsx.ReadDir(dir)
	if err != nil {
		diag.FileError(dir, err)
		c.status = 2
		return
	}
	for _, n := range names {
		path := fsx.Child(dir, n)
		info, err := fsx.Lstat(path)
		if err != nil {
			diag.FileError(path, err)
			c.status = 2
			continue
		}
		if info.IsLink() {
			continue
		}
		c.change(path, info)
		if info.IsDir() {
			c.below(path)
		}
	}
}

func Main(args []string) int {
	recursive := false
	p := opts.New(args, "R")
	for p.Next() {
		recursive = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	mode, ok := fsx.ParseMode(ops[0])
	if !ok {
		return diag.InvalidArgument(ops[0])
	}
	c := &changer{mode: mode}
	for _, path := range ops[1:] {
		info, err := fsx.Stat(path)
		if err != nil {
			diag.FileError(path, err)
			c.status = 2
			continue
		}
		c.change(path, info)
		if recursive && info.IsDir() {
			c.below(path)
		}
	}
	return c.status
}
