// Package dirname implements dirname NAME (spec/standard.md).
package dirname

import (
	"strings"

	"toolb/internal/lib/diag"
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
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	name := strings.TrimRight(ops[0], "/")
	var res string
	switch i := strings.LastIndexByte(name, '/'); {
	case ops[0] != "" && name == "":
		res = "/"
	case i < 0:
		res = "."
	default:
		res = strings.TrimRight(name[:i], "/")
		if res == "" {
			res = "/"
		}
	}
	stream.WriteString(res)
	stream.WriteByte('\n')
	return 0
}
