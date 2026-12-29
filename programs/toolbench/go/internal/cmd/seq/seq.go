// Package seq implements seq [-w] [-s SEP] [FIRST [INCR]] LAST
// (spec/standard.md). An argument "-" followed by a digit is an operand.
package seq

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	sep, wide := "\n", false
	i := 1
scan:
	for ; i < len(args); i++ {
		a := args[i]
		if a == "--" {
			i++
			break
		}
		if len(a) < 2 || a[0] != '-' || a[1] >= '0' && a[1] <= '9' {
			break
		}
		for j := 1; j < len(a); j++ {
			switch a[j] {
			case 'w':
				wide = true
			case 's':
				if j+1 < len(a) {
					sep = a[j+1:]
				} else if i++; i < len(args) {
					sep = args[i]
				} else {
					return diag.Usage("missing argument: ", "-s")
				}
				continue scan
			default:
				return diag.Usage("invalid option: ", "-"+a[j:j+1])
			}
		}
	}
	ops := args[i:]
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 3 {
		return diag.ExtraOperand(ops[3])
	}
	vals := make([]int64, len(ops))
	for k, s := range ops {
		v, ok := numconv.ParseInt(s)
		if !ok {
			return diag.InvalidNumber(s)
		}
		vals[k] = v
	}
	first, incr, last := int64(1), int64(1), vals[len(vals)-1]
	if len(vals) >= 2 {
		first = vals[0]
	}
	if len(vals) == 3 {
		incr = vals[1]
		if incr == 0 {
			return diag.InvalidArgument(ops[1])
		}
	}
	width := 0
	if wide {
		width = max(len(strconv.FormatInt(first, 10)), len(strconv.FormatInt(last, 10)))
	}
	var buf []byte
	any := false
	for v := first; incr > 0 && v <= last || incr < 0 && v >= last; v += incr {
		if any {
			stream.WriteString(sep)
		}
		any = true
		buf = buf[:0]
		u := uint64(v)
		if v < 0 {
			buf = append(buf, '-')
			u = uint64(-v)
			stream.Write(numconv.AppendUintPad(buf, u, 10, width-1, '0'))
		} else {
			stream.Write(numconv.AppendUintPad(buf, u, 10, width, '0'))
		}
	}
	if any {
		stream.WriteByte('\n')
	}
	return 0
}
