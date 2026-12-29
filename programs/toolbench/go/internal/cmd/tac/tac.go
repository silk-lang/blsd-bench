// Package tac implements tac [FILE] (spec/standard.md).
package tac

import (
	"bytes"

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
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	// Walk back from the end: each line runs from just after the previous
	// LF to its own terminator (or the end of data).
	end := len(data)
	for end > 0 {
		start := bytes.LastIndexByte(data[:end-1], '\n') + 1
		stream.Write(data[start:end])
		end = start
	}
	return 0
}
