// Package unexpand implements unexpand [-a] [-t N] [FILE] (spec/small.md).
package unexpand

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func isBlank(c byte) bool { return c == ' ' || c == '\t' }

func Main(args []string) int {
	all, tArg, hasT := false, "", false
	p := opts.New(args, "at:")
	for p.Next() {
		switch p.Letter {
		case 'a':
			all = true
		case 't':
			tArg, hasT = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	n := int64(8)
	if hasT {
		v, ok := numconv.ParsePositive(tArg)
		if !ok {
			return diag.InvalidNumber(tArg)
		}
		n = v
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	f, err := stream.Open(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	defer stream.Close(f)
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		convert(line, n, all)
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}

// convert writes line with its leading run of blanks (every run with all)
// turned into tabs where the run crosses a tab stop.
func convert(line []byte, n int64, all bool) {
	var col int64
	start := 0 // pending bytes copied unchanged
	for i := 0; i < len(line); {
		if !isBlank(line[i]) {
			if !all {
				break
			}
			col++
			i++
			continue
		}
		j, c0, c1 := i, col, col
		for ; j < len(line) && isBlank(line[j]); j++ {
			if line[j] == '\t' {
				c1 += n - c1%n
			} else {
				c1++
			}
		}
		first := (c0/n + 1) * n // first stop after c0
		if first <= c1 && !(j-i == 1 && line[i] == ' ') {
			stream.Write(line[start:i])
			stops := (c1-first)/n + 1
			stream.WriteRepeat('\t', stops)
			stream.WriteRepeat(' ', c1-(first+(stops-1)*n))
			start = j
		}
		col, i = c1, j
		if !all {
			break
		}
	}
	stream.Write(line[start:])
}
