// Package column implements column [-t] [-s SEPS] [-o OSEP] [-c WIDTH]
// [FILE] (spec/full.md).
package column

import (
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	table := false
	seps, osep, cArg := " \t", "  ", ""
	var hasS, hasO, hasC bool
	p := opts.New(args, "ts:o:c:")
	for p.Next() {
		switch p.Letter {
		case 't':
			table = true
		case 's':
			seps, hasS = p.Arg, true
		case 'o':
			osep, hasO = p.Arg, true
		case 'c':
			cArg, hasC = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	if (hasS || hasO) && !table {
		return diag.MissingOption()
	}
	width := int64(80)
	if hasC {
		v, ok := numconv.ParsePositive(cArg)
		if !ok {
			return diag.InvalidNumber(cArg)
		}
		width = v
	}
	if seps == "" {
		return diag.InvalidArgument("")
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	var entries []string
	for _, l := range lines.Contents(data) {
		if len(l) > 0 {
			entries = append(entries, string(l))
		}
	}
	if table {
		printTable(entries, seps, osep)
		return 0
	}
	w := 0
	for _, e := range entries {
		w = max(w, len(e))
	}
	w = (w + 7) / 8 * 8
	if w == 0 {
		return 0
	}
	cols := max(1, int(width/int64(w)))
	rows := (len(entries) + cols - 1) / cols
	for r := 0; r < rows; r++ {
		var row []string
		for c := 0; c < cols; c++ {
			if k := c*rows + r; k < len(entries) {
				row = append(row, entries[k])
			}
		}
		for k, e := range row {
			stream.WriteString(e)
			if k < len(row)-1 {
				stream.WriteString(strings.Repeat(" ", w-len(e)))
			}
		}
		stream.WriteByte('\n')
	}
	return 0
}

func printTable(entries []string, seps, osep string) {
	var rows [][]string
	var widths []int
	for _, e := range entries {
		fields := split(e, seps)
		if len(fields) == 0 {
			continue
		}
		for k, f := range fields {
			if k == len(widths) {
				widths = append(widths, 0)
			}
			widths[k] = max(widths[k], len(f))
		}
		rows = append(rows, fields)
	}
	for _, fields := range rows {
		for k, f := range fields {
			stream.WriteString(f)
			if k < len(fields)-1 {
				stream.WriteString(strings.Repeat(" ", widths[k]-len(f)) + osep)
			}
		}
		stream.WriteByte('\n')
	}
}

// split cuts s at runs of bytes from seps, ignoring leading and trailing
// runs.
func split(s, seps string) []string {
	var out []string
	for i := 0; i < len(s); {
		for i < len(s) && strings.IndexByte(seps, s[i]) >= 0 {
			i++
		}
		j := i
		for j < len(s) && strings.IndexByte(seps, s[j]) < 0 {
			j++
		}
		if j > i {
			out = append(out, s[i:j])
		}
		i = j
	}
	return out
}
