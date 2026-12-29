// Package ln implements ln [-s] [-f] TARGET... [DEST] (spec/full.md).
package ln

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	symbolic, force := false, false
	p := opts.New(args, "sf")
	for p.Next() {
		if p.Letter == 's' {
			symbolic = true
		} else {
			force = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	var pairs []fsx.Pair
	if len(ops) == 1 {
		pairs = []fsx.Pair{{Src: ops[0], Dst: fsx.LastComponent(ops[0])}}
	} else {
		dest := ops[len(ops)-1]
		var ok bool
		if pairs, ok = fsx.Destinations(ops[:len(ops)-1], dest); !ok {
			diag.FileError(dest, syscall.ENOTDIR)
			return 2
		}
	}
	status := 0
	for _, pr := range pairs {
		if info, err := fsx.Lstat(pr.Dst); err == nil && force {
			if info.IsDir() {
				diag.FileError(pr.Dst, syscall.EISDIR)
				status = 2
				continue
			}
			if err := syscall.Unlink(pr.Dst); err != nil {
				diag.FileError(pr.Dst, err)
				status = 2
				continue
			}
		}
		var err error
		if symbolic {
			err = syscall.Symlink(pr.Src, pr.Dst)
		} else {
			err = syscall.Link(pr.Src, pr.Dst)
		}
		if err != nil {
			name := pr.Src
			if symbolic || err == syscall.EEXIST {
				name = pr.Dst
			}
			diag.FileError(name, err)
			status = 2
		}
	}
	return status
}
