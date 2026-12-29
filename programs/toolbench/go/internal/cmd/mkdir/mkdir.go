// Package mkdir implements mkdir [-p] [-m MODE] DIR... (spec/full.md).
package mkdir

import (
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
)

// makeParents creates the missing leading directories of dir (-p): each
// prefix that ends before a slash and is followed by more than slashes.
func makeParents(dir string) error {
	for i := 1; i < len(dir); i++ {
		if dir[i] != '/' || dir[i-1] == '/' || strings.Trim(dir[i:], "/") == "" {
			continue
		}
		if err := syscall.Mkdir(dir[:i], 0o777); err != nil && err != syscall.EEXIST {
			return err
		}
	}
	return nil
}

func Main(args []string) int {
	parents, modeArg, hasM := false, "", false
	p := opts.New(args, "pm:")
	for p.Next() {
		if p.Letter == 'p' {
			parents = true
		} else {
			modeArg, hasM = p.Arg, true
		}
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
	for _, dir := range ops {
		if parents {
			if err := makeParents(dir); err != nil {
				diag.FileError(dir, err)
				status = 2
				continue
			}
		}
		if err := syscall.Mkdir(dir, 0o777); err != nil {
			if parents && err == syscall.EEXIST {
				if info, serr := fsx.Stat(dir); serr == nil && info.IsDir() {
					continue
				}
			}
			diag.FileError(dir, err)
			status = 2
			continue
		}
		if hasM {
			if err := syscall.Chmod(dir, mode.Apply(0o777, true)); err != nil {
				diag.FileError(dir, err)
				status = 2
			}
		}
	}
	return status
}
