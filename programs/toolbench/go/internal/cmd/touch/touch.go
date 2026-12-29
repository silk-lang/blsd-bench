// Package touch implements touch [-c] [-d @EPOCH] FILE... (spec/full.md).
package touch

import (
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
)

// utimeNow asks utimensat for the current time.
const utimeNow = 1<<30 - 1

func Main(args []string) int {
	noCreate, dArg, hasD := false, "", false
	p := opts.New(args, "cd:")
	for p.Next() {
		if p.Letter == 'c' {
			noCreate = true
		} else {
			dArg, hasD = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	t := syscall.Timespec{Nsec: utimeNow}
	if hasD {
		v, ok := int64(0), false
		if strings.HasPrefix(dArg, "@") {
			v, ok = numconv.ParseInt(dArg[1:])
		}
		if !ok {
			return diag.InvalidNumber(dArg)
		}
		t = syscall.Timespec{Sec: v}
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, f := range ops {
		err := fsx.SetTimesFollow(f, t)
		if err == syscall.ENOENT {
			if noCreate {
				continue
			}
			fd, oerr := syscall.Open(f, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0o666)
			if oerr == nil {
				syscall.Close(fd)
				err = fsx.SetTimesFollow(f, t)
			} else {
				err = oerr
			}
		}
		if err != nil {
			diag.FileError(f, err)
			status = 2
		}
	}
	return status
}
