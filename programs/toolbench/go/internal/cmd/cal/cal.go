// Package cal implements cal [MONTH YEAR] (spec/standard.md).
package cal

import (
	"strconv"
	"time"

	"toolb/internal/lib/civil"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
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
	if len(ops) == 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	var year, month int64
	if len(ops) == 2 {
		var ok bool
		if month, ok = numconv.ParseCount(ops[0]); !ok || month < 1 || month > 12 {
			return diag.InvalidArgument(ops[0])
		}
		if year, ok = numconv.ParseCount(ops[1]); !ok || year < 1 || year > 9999 {
			return diag.InvalidArgument(ops[1])
		}
	} else {
		days, _ := civil.SplitEpoch(time.Now().Unix())
		year, month, _ = civil.FromDays(days)
	}
	title := civil.MonthNames[month-1] + " " + strconv.FormatInt(year, 10)
	stream.WriteRepeat(' ', int64((20-len(title))/2))
	stream.WriteString(title + "\nSu Mo Tu We Th Fr Sa\n")
	start := civil.Weekday(civil.ToDays(year, month, 1))
	ndays := civil.MonthDays(year, month)
	var row []byte
	col := int64(0)
	for k := int64(0); k < start; k++ {
		if k > 0 {
			row = append(row, ' ')
		}
		row = append(row, ' ', ' ')
		col++
	}
	for day := int64(1); day <= ndays; day++ {
		if col > 0 {
			row = append(row, ' ')
		}
		row = numconv.AppendUintPad(row, uint64(day), 10, 2, ' ')
		if col++; col == 7 || day == ndays {
			stream.Write(append(row, '\n'))
			row, col = row[:0], 0
		}
	}
	return 0
}
