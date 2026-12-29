// Package colrm implements colrm [START [END]] (spec/full.md).
package colrm

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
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
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	start, end := int64(0), int64(-1) // 1-based; 0: remove nothing; -1: to the line end
	if len(ops) >= 1 {
		v, ok := numconv.ParseCount(ops[0])
		if !ok {
			return diag.InvalidNumber(ops[0])
		}
		if v == 0 {
			return diag.InvalidArgument(ops[0])
		}
		start = v
	}
	if len(ops) == 2 {
		v, ok := numconv.ParseCount(ops[1])
		if !ok {
			return diag.InvalidNumber(ops[1])
		}
		if v == 0 || v < start {
			return diag.InvalidArgument(ops[1])
		}
		end = v
	}
	in, _ := stream.Open("-")
	r := lines.New(in)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		term := line[len(content):]
		if start > 0 {
			n := int64(len(content))
			a := min(start-1, n)
			b := n
			if end >= 0 {
				b = min(end, n)
			}
			stream.Write(content[:a])
			stream.Write(content[b:])
		} else {
			stream.Write(content)
		}
		stream.Write(term)
	}
	if r.Err != nil {
		diag.FileError("-", r.Err)
		return 2
	}
	return 0
}
