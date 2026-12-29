// Package od implements od [-A RADIX] [-t TYPE] [FILE] (spec/standard.md).
package od

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// unitType is one -t TYPE: unit size, base, field width and padding.
type unitType struct {
	size, base, width int
	pad               byte
}

var types = map[string]unitType{
	"o1": {1, 8, 3, '0'}, "x1": {1, 16, 2, '0'}, "u1": {1, 10, 3, ' '}, "d1": {1, 10, 4, ' '},
	"c": {1, 0, 0, 0}, "o2": {2, 8, 6, '0'}, "x2": {2, 16, 4, '0'}, "u2": {2, 10, 5, ' '},
}

// radixes maps -A RADIX to the address base and width (0: no address).
var radixes = map[string][2]int{"o": {8, 7}, "d": {10, 7}, "x": {16, 6}, "n": {0, 0}}

var charEscapes = map[byte]string{0: `\0`, 7: `\a`, 8: `\b`, 9: `\t`, 10: `\n`, 11: `\v`, 12: `\f`, 13: `\r`}

func Main(args []string) int {
	radix, typ := "o", "o2"
	p := opts.New(args, "A:t:")
	for p.Next() {
		if p.Letter == 'A' {
			radix = p.Arg
		} else {
			typ = p.Arg
		}
	}
	if p.Failed() {
		return 2
	}
	addr, ok := radixes[radix]
	if !ok {
		return diag.InvalidArgument(radix)
	}
	t, ok := types[typ]
	if !ok {
		return diag.InvalidArgument(typ)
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
		line = line[:0]
		if addr[0] != 0 {
			line = numconv.AppendUintPad(line, off, addr[0], addr[1], '0')
		}
		line = appendUnits(line, chunk, typ, t)
		stream.Write(append(line, '\n'))
	})
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	if addr[0] != 0 {
		stream.Write(append(numconv.AppendUintPad(line[:0], off, addr[0], addr[1], '0'), '\n'))
	}
	return 0
}

func appendUnits(line, chunk []byte, typ string, t unitType) []byte {
	if t.size == 2 {
		for k := 0; k < len(chunk); k += 2 {
			v := uint64(chunk[k])
			if k+1 < len(chunk) {
				v |= uint64(chunk[k+1]) << 8
			}
			line = numconv.AppendUintPad(append(line, ' '), v, t.base, t.width, t.pad)
		}
		return line
	}
	for _, c := range chunk {
		switch {
		case typ == "d1":
			line = numconv.AppendIntPad(append(line, ' '), int64(int8(c)), t.width)
		case typ != "c":
			line = numconv.AppendUintPad(append(line, ' '), uint64(c), t.base, t.width, t.pad)
		case charEscapes[c] != "":
			line = append(append(line, "  "...), charEscapes[c]...)
		case c >= 0x20 && c <= 0x7E:
			line = append(line, ' ', ' ', ' ', c)
		default:
			line = numconv.AppendUintPad(append(line, ' '), uint64(c), 8, 3, '0')
		}
	}
	return line
}
