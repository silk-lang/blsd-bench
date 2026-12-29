// Package look implements look [-f] STRING FILE (spec/full.md).
package look

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func lower(c byte) byte {
	if c >= 'A' && c <= 'Z' {
		return c + 'a' - 'A'
	}
	return c
}

func Main(args []string) int {
	fold := false
	p := opts.New(args, "f")
	for p.Next() {
		fold = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	prefix, op := ops[0], ops[1]
	f, err := stream.Open(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	defer stream.Close(f)
	found := false
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		if len(content) < len(prefix) {
			continue
		}
		match := true
		for i := 0; i < len(prefix); i++ {
			a, b := content[i], prefix[i]
			if fold {
				a, b = lower(a), lower(b)
			}
			if a != b {
				match = false
				break
			}
		}
		if match {
			stream.Write(content)
			stream.WriteByte('\n')
			found = true
		}
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	if !found {
		return 1
	}
	return 0
}
