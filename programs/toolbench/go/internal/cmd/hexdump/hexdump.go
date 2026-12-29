// Package hexdump implements hexdump [-C] [FILE] (spec/standard.md).
package hexdump

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	canonical := false
	p := opts.New(args, "C")
	for p.Next() {
		canonical = true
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
	addrWidth := 7
	if canonical {
		addrWidth = 8
	}
	var line, prev []byte
	starred := false
	off := uint64(0)
	err = stream.ReadBlocks(f, 16, func(chunk []byte) {
		defer func() { off += uint64(len(chunk)) }()
		if len(chunk) == 16 && bytes.Equal(chunk, prev) {
			if !starred {
				stream.WriteString("*\n")
				starred = true
			}
			return
		}
		starred = false
		prev = append(prev[:0], chunk...)
		line = numconv.AppendUintPad(line[:0], off, 16, addrWidth, '0')
		if canonical {
			line = appendCanonical(line, chunk)
		} else {
			for k := 0; k < len(chunk); k += 2 {
				v := uint64(chunk[k])
				if k+1 < len(chunk) {
					v |= uint64(chunk[k+1]) << 8
				}
				line = numconv.AppendUintPad(append(line, ' '), v, 16, 4, '0')
			}
		}
		stream.Write(append(line, '\n'))
	})
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	stream.Write(append(numconv.AppendUintPad(line[:0], off, 16, addrWidth, '0'), '\n'))
	return 0
}

// appendCanonical appends the -C hex area (49 columns) and the text column.
func appendCanonical(line, chunk []byte) []byte {
	line = append(line, ' ', ' ')
	start := len(line)
	for i, c := range chunk {
		line = append(numconv.AppendUintPad(line, uint64(c), 16, 2, '0'), ' ')
		if i == 7 {
			line = append(line, ' ')
		}
	}
	for len(line)-start < 49 {
		line = append(line, ' ')
	}
	line = append(line, ' ', '|')
	for _, c := range chunk {
		if c < 0x20 || c > 0x7E {
			c = '.'
		}
		line = append(line, c)
	}
	return append(line, '|')
}
