// Package truncate implements truncate -s SIZE FILE... (spec/full.md).
package truncate

import (
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
)

func Main(args []string) int {
	sArg, hasS := "", false
	p := opts.New(args, "s:")
	for p.Next() {
		sArg, hasS = p.Arg, true
	}
	if p.Failed() {
		return 2
	}
	if !hasS {
		return diag.MissingOption()
	}
	rel, s := byte(0), sArg
	if len(s) > 0 && (s[0] == '+' || s[0] == '-') {
		rel, s = s[0], s[1:]
	}
	size, ok := numconv.ParseSize(s)
	if !ok {
		return diag.InvalidNumber(sArg)
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, f := range ops {
		fd, err := syscall.Open(f, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_NONBLOCK|syscall.O_CLOEXEC, 0o666)
		if err != nil {
			diag.FileError(f, err)
			status = 2
			continue
		}
		var st syscall.Stat_t
		err = syscall.Fstat(fd, &st)
		if err == nil {
			n := size
			switch rel {
			case '+':
				n = st.Size + size
				if n < 0 {
					err = syscall.EIO // beyond the largest offset
				}
			case '-':
				n = max(0, st.Size-size)
			}
			if err == nil {
				err = syscall.Ftruncate(fd, n)
			}
		}
		syscall.Close(fd)
		if err != nil {
			diag.FileError(f, err)
			status = 2
		}
	}
	return status
}
