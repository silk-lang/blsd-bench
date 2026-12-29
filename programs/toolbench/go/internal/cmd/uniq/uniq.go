// Package uniq implements uniq [-cdu] [FILE] (spec/small.md).
package uniq

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	var counts, dups, singles bool
	p := opts.New(args, "cdu")
	for p.Next() {
		switch p.Letter {
		case 'c':
			counts = true
		case 'd':
			dups = true
		case 'u':
			singles = true
		}
	}
	if p.Failed() {
		return 2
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
	var group []byte // content of the current group
	var size uint64  // its number of lines, 0 before the first line
	emit := func() {
		if size == 0 || dups && size < 2 || singles && size > 1 {
			return
		}
		if counts {
			stream.WriteUintPadded(size, 7)
			stream.WriteByte(' ')
		}
		stream.Write(group)
		stream.WriteByte('\n')
	}
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		if size > 0 && bytes.Equal(content, group) {
			size++
			continue
		}
		emit()
		group, size = append(group[:0], content...), 1
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	emit()
	return 0
}
