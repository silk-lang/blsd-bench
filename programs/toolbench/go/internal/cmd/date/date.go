// Package date implements date [-u] [-d @EPOCH] [+FORMAT] (spec/standard.md):
// always UTC.
package date

import (
	"strings"
	"time"

	"toolb/internal/lib/civil"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// Epoch seconds of 0001-01-01T00:00:00 and 9999-12-31T23:59:59.
const minEpoch, maxEpoch = -62135596800, 253402300799

func Main(args []string) int {
	dArg, hasD := "", false
	p := opts.New(args, "ud:")
	for p.Next() {
		if p.Letter == 'd' {
			dArg, hasD = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	format := "%a %b %e %H:%M:%S UTC %Y"
	if len(ops) == 1 {
		if !strings.HasPrefix(ops[0], "+") {
			return diag.InvalidArgument(ops[0])
		}
		format = ops[0][1:]
	}
	var t int64
	if hasD {
		v, ok := int64(0), false
		if strings.HasPrefix(dArg, "@") {
			v, ok = numconv.ParseInt(dArg[1:])
		}
		if !ok || v < minEpoch || v > maxEpoch {
			return diag.InvalidArgument(dArg)
		}
		t = v
	} else {
		t = time.Now().Unix()
	}
	stream.Write(append(appendDate(nil, format, t), '\n'))
	return 0
}

func pad(dst []byte, v int64, width int, c byte) []byte {
	return numconv.AppendUintPad(dst, uint64(v), 10, width, c)
}

// appendDate appends format with its directives expanded for time t.
func appendDate(dst []byte, format string, t int64) []byte {
	days, secs := civil.SplitEpoch(t)
	y, m, d := civil.FromDays(days)
	hh, mm, ss := secs/3600, secs/60%60, secs%60
	wd := civil.Weekday(days)
	yday := days - civil.ToDays(y, 1, 1) + 1
	for i := 0; i < len(format); i++ {
		c := format[i]
		if c != '%' || i+1 == len(format) {
			dst = append(dst, c)
			continue
		}
		i++
		switch format[i] {
		case 'Y':
			dst = pad(dst, y, 4, '0')
		case 'y':
			dst = pad(dst, y%100, 2, '0')
		case 'm':
			dst = pad(dst, m, 2, '0')
		case 'd':
			dst = pad(dst, d, 2, '0')
		case 'H':
			dst = pad(dst, hh, 2, '0')
		case 'M':
			dst = pad(dst, mm, 2, '0')
		case 'S':
			dst = pad(dst, ss, 2, '0')
		case 'e':
			dst = pad(dst, d, 2, ' ')
		case 'j':
			dst = pad(dst, yday, 3, '0')
		case 'a':
			dst = append(dst, civil.DayNames[wd][:3]...)
		case 'A':
			dst = append(dst, civil.DayNames[wd]...)
		case 'b':
			dst = append(dst, civil.MonthNames[m-1][:3]...)
		case 'B':
			dst = append(dst, civil.MonthNames[m-1]...)
		case 'u':
			dst = pad(dst, (wd+6)%7+1, 1, '0')
		case 'w':
			dst = pad(dst, wd, 1, '0')
		case 's':
			dst = numconv.AppendInt(dst, t)
		case 'F':
			dst = appendDate(dst, "%Y-%m-%d", t)
		case 'T':
			dst = appendDate(dst, "%H:%M:%S", t)
		case 'D':
			dst = appendDate(dst, "%m/%d/%y", t)
		case 'Z':
			dst = append(dst, "UTC"...)
		case 'n':
			dst = append(dst, '\n')
		case 't':
			dst = append(dst, '\t')
		case '%':
			dst = append(dst, '%')
		default:
			dst = append(dst, '%', format[i])
		}
	}
	return dst
}
