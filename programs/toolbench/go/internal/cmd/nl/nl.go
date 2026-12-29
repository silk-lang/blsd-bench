// Package nl implements nl [-b STYLE] [-w WIDTH] [-s SEP] [FILE]
// (spec/small.md).
package nl

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	style, wArg, sep := "t", "", "\t"
	hasW := false
	p := opts.New(args, "b:w:s:")
	for p.Next() {
		switch p.Letter {
		case 'b':
			style = p.Arg
		case 'w':
			wArg, hasW = p.Arg, true
		case 's':
			sep = p.Arg
		}
	}
	if p.Failed() {
		return 2
	}
	if style != "t" && style != "a" {
		return diag.InvalidArgument(style)
	}
	width := int64(6)
	if hasW {
		v, ok := numconv.ParsePositive(wArg)
		if !ok {
			return diag.InvalidNumber(wArg)
		}
		width = v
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
	var n uint64
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		if style == "a" || len(lines.Content(line)) > 0 {
			n++
			stream.WriteUintPadded(n, width)
			stream.WriteString(sep)
		} else {
			stream.WriteRepeat(' ', width+int64(len(sep)))
		}
		stream.Write(line)
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}
