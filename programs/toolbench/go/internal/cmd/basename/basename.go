// Package basename implements basename NAME [SUFFIX] (spec/standard.md).
package basename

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
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	name := ops[0]
	trimmed := strings.TrimRight(name, "/")
	res := ""
	switch {
	case name == "":
	case trimmed == "":
		res = "/"
	default:
		res = trimmed[strings.LastIndexByte(trimmed, '/')+1:]
		if len(ops) == 2 {
			if sfx := ops[1]; sfx != "" && res != sfx {
				res = strings.TrimSuffix(res, sfx)
			}
		}
	}
	stream.WriteString(res)
	stream.WriteByte('\n')
	return 0
}
