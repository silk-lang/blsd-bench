// Package xxd implements xxd [-p] [-r] [-c COLS] [FILE] (spec/full.md).
package xxd

import (
	"bytes"

	"toolb/internal/lib/codec"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func isSpace(c byte) bool {
	return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'
}

func Main(args []string) int {
	var plain, reverse, hasC bool
	cArg := ""
	p := opts.New(args, "prc:")
	for p.Next() {
		switch p.Letter {
		case 'p':
			plain = true
		case 'r':
			reverse = true
		case 'c':
			cArg, hasC = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	cols := int64(16)
	if plain {
		cols = 30
	}
	if hasC {
		v, ok := numconv.ParsePositive(cArg)
		if !ok {
			return diag.InvalidNumber(cArg)
		}
		cols = v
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
	if reverse {
		data, err := stream.ReadAll(f)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		out, ok := unhex(data, plain)
		if !ok {
			return diag.DataError(op)
		}
		stream.Write(out)
		return 0
	}
	var line []byte
	off := uint64(0)
	err = stream.ReadBlocks(f, int(cols), func(chunk []byte) {
		defer func() { off += uint64(len(chunk)) }()
		if plain {
			stream.Write(append(codec.HexEncode(line[:0], chunk), '\n'))
			return
		}
		line = append(numconv.AppendUintPad(line[:0], off, 16, 8, '0'), ':', ' ')
		start := len(line)
		for i, c := range chunk {
			line = codec.HexEncode(line, []byte{c})
			if i%2 == 1 {
				line = append(line, ' ')
			}
		}
		for int64(len(line)-start) < 2*cols+(cols+1)/2 {
			line = append(line, ' ')
		}
		line = append(line, ' ')
		for _, c := range chunk {
			if c < 0x20 || c > 0x7E {
				c = '.'
			}
			line = append(line, c)
		}
		stream.Write(append(line, '\n'))
	})
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	return 0
}

// unhex decodes a plain (-p) or default xxd dump.
func unhex(data []byte, plain bool) ([]byte, bool) {
	var digits []byte
	if plain {
		for _, c := range data {
			if !isSpace(c) {
				digits = append(digits, c)
			}
		}
	} else {
		for _, l := range lines.Contents(data) {
			i := bytes.Index(l, []byte(": "))
			if i < 0 {
				continue
			}
			area := l[i+2:]
			if j := bytes.Index(area, []byte("  ")); j >= 0 {
				area = area[:j]
			}
			n := len(digits)
			for _, c := range area {
				if c != ' ' {
					digits = append(digits, c)
				}
			}
			if (len(digits)-n)%2 != 0 {
				return nil, false // each line holds whole bytes
			}
		}
	}
	return codec.HexDecode(nil, digits)
}
