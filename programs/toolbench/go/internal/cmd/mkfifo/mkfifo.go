// Package mkfifo implements mkfifo [-m MODE] NAME... (spec/full.md).
package mkfifo

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	modeArg, hasM := "", false
	p := opts.New(args, "m:")
	for p.Next() {
		modeArg, hasM = p.Arg, true
	}
	if p.Failed() {
		return 2
	}
	var mode fsx.Mode
	if hasM {
		var ok bool
		if mode, ok = fsx.ParseMode(modeArg); !ok {
			return diag.InvalidArgument(modeArg)
		}
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, name := range ops {
		err := syscall.Mkfifo(name, 0o666)
		if err == nil && hasM {
			err = syscall.Chmod(name, mode.Apply(0o666, false))
		}
		if err != nil {
			diag.FileError(name, err)
			status = 2
		}
	}
	return status
}
