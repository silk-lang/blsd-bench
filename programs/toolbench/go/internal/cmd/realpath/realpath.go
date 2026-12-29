// Package realpath implements realpath PATH... (spec/standard.md).
package realpath

import (
	"strings"
	"syscall"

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
		res, err := fsx.Realpath(op)
		if err == nil && strings.HasSuffix(op, "/") {
			if info, serr := fsx.Stat(res); serr != nil || !info.IsDir() {
				err = syscall.ENOTDIR
			}
		}
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		stream.WriteString(res)
		stream.WriteByte('\n')
	}
	return status
}
