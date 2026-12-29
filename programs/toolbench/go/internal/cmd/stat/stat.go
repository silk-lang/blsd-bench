// Package stat implements stat [-L] [-c FORMAT] PATH... (spec/standard.md).
package stat

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	follow, format := false, "%n %F %a %s"
	p := opts.New(args, "Lc:")
	for p.Next() {
		if p.Letter == 'L' {
			follow = true
		} else {
			format = p.Arg
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	var line []byte
	for _, op := range ops {
		stat := fsx.Lstat
		if follow {
			stat = fsx.Stat
		}
		info, err := stat(op)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		line = line[:0]
		for i := 0; i < len(format); i++ {
			c := format[i]
			if c != '%' || i+1 == len(format) {
				line = append(line, c)
				continue
			}
			i++
			switch d := format[i]; d {
			case 'n':
				line = append(line, op...)
			case 'F':
				line = append(line, info.TypeName()...)
			case 's':
				line = strconv.AppendInt(line, info.Size, 10)
			case 'a':
				line = numconv.AppendUintPad(line, uint64(info.Perm()), 8, 0, 0)
			case 'A':
				line = append(line, info.ModeString()...)
			case 'Y':
				line = strconv.AppendInt(line, info.Mtime, 10)
			case 'h':
				line = numconv.AppendUint(line, info.Nlink)
			case '%':
				line = append(line, '%')
			default:
				line = append(line, '%', d)
			}
		}
		stream.Write(append(line, '\n'))
	}
	return status
}
