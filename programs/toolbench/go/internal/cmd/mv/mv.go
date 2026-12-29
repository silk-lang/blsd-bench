// Package mv implements mv SRC... DEST (spec/full.md).
package mv

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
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
	dest := ops[len(ops)-1]
	pairs, ok := fsx.Destinations(ops[:len(ops)-1], dest)
	if !ok {
		diag.FileError(dest, syscall.ENOTDIR)
		return 2
	}
	status := 0
	report := func(path string, err error) {
		diag.FileError(path, err)
		status = 2
	}
	for _, pr := range pairs {
		err := syscall.Rename(pr.Src, pr.Dst)
		if err == nil {
			continue
		}
		if err != syscall.EXDEV {
			report(pr.Src, err)
			continue
		}
		c := &fsx.Copier{Recursive: true, Preserve: true}
		c.Copy(pr.Src, pr.Dst)
		if c.Failed {
			status = 2
			continue
		}
		if info, err := fsx.Lstat(pr.Src); err == nil && info.IsDir() {
			if !fsx.RemoveDir(pr.Src, false, report) {
				status = 2
			}
		} else if err := syscall.Unlink(pr.Src); err != nil {
			report(pr.Src, err)
		}
	}
	return status
}
