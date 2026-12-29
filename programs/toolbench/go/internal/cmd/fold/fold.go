// Package fold implements fold [-s] [-w WIDTH] [FILE] (spec/small.md).
package fold

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	atSpaces, wArg, hasW := false, "", false
	p := opts.New(args, "sw:")
	for p.Next() {
		switch p.Letter {
		case 's':
			atSpaces = true
		case 'w':
			wArg, hasW = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	width := int64(80)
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
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		body := lines.Content(line)
		term := line[len(body):]
		for int64(len(body)) > width {
			cut := int(width)
			if atSpaces {
				if sp := bytes.LastIndexByte(body[:cut], ' '); sp >= 0 {
					cut = sp + 1
				}
			}
			stream.Write(body[:cut])
			stream.WriteByte('\n')
			body = body[cut:]
		}
		stream.Write(body)
		stream.Write(term)
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}
