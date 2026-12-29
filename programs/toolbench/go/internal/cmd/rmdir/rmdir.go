// Package rmdir implements rmdir [-p] DIR... (spec/full.md).
package rmdir

import (
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	parents := false
	p := opts.New(args, "p")
	for p.Next() {
		parents = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, dir := range ops {
		path := dir
		if parents {
			if path = strings.TrimRight(dir, "/"); path == "" {
				path = dir
			}
		}
		for {
			if err := syscall.Rmdir(path); err != nil {
				diag.FileError(path, err)
				status = 2
				break
			}
			if !parents {
				break
			}
			i := strings.LastIndexByte(path, '/')
			if i < 0 {
				break
			}
			path = strings.TrimRight(path[:i], "/")
			if path == "" {
				break
			}
		}
	}
	return status
}
