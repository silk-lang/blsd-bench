// Package uuencode implements uuencode [FILE] NAME (spec/full.md).
package uuencode

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func enc(v byte) byte {
	if v == 0 {
		return '`'
	}
	return 32 + v
}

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
	op, name, mode := "-", ops[len(ops)-1], uint32(0o644)
	if len(ops) == 2 && ops[0] != "-" {
		op = ops[0]
		info, err := fsx.Stat(op)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		mode = info.Mode & 0o777
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	stream.WriteString("begin " + strconv.FormatUint(uint64(mode), 8) + " " + name + "\n")
	var line []byte
	for len(data) > 0 {
		n := min(45, len(data))
		chunk := data[:n]
		data = data[n:]
		line = append(line[:0], byte(32+n))
		for k := 0; k < n; k += 3 {
			var g [3]byte
			copy(g[:], chunk[k:])
			line = append(line, enc(g[0]>>2), enc((g[0]&3)<<4|g[1]>>4), enc((g[1]&15)<<2|g[2]>>6), enc(g[2]&63))
		}
		stream.Write(append(line, '\n'))
	}
	stream.WriteString("`\nend\n")
	return 0
}
