// Package rm implements rm [-r] [-f] PATH... (spec/full.md).
package rm

import (
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	recursive, force := false, false
	p := opts.New(args, "rf")
	for p.Next() {
		if p.Letter == 'r' {
			recursive = true
		} else {
			force = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 && !force {
		return diag.MissingOperand()
	}
	status := 0
	report := func(path string, err error) {
		diag.FileError(path, err)
		status = 2
	}
	for _, op := range ops {
		last := fsx.LastComponent(op)
		if last == "." || last == ".." || strings.Trim(op, "/") == "" && op != "" {
			diag.Print(op + ": refusing to remove")
			status = 2
			continue
		}
		info, err := fsx.Lstat(op)
		if err != nil {
			if !(force && err == syscall.ENOENT) {
				report(op, err)
			}
			continue
		}
		if !info.IsDir() {
			if err := syscall.Unlink(op); err != nil {
				report(op, err)
			}
			continue
		}
		if !recursive {
			report(op, syscall.EISDIR)
			continue
		}
		fsx.RemoveDir(op, force, report)
	}
	return status
}
