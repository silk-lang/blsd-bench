// Package split implements split [-l LINES | -b BYTES] [-a LEN]
// [FILE [PREFIX]] (spec/standard.md).
package split

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// suffix returns the k-th suffix of width letters (aa, ab, ...), or false
// when there are not that many.
func suffix(k, width int64) (string, bool) {
	s := bytes.Repeat([]byte{'a'}, int(width))
	for i := len(s) - 1; i >= 0 && k > 0; i-- {
		s[i] = byte('a' + k%26)
		k /= 26
	}
	return string(s), k == 0
}

func Main(args []string) int {
	var lArg, bArg, aArg string
	var hasL, hasB, hasA bool
	p := opts.New(args, "l:b:a:")
	for p.Next() {
		switch p.Letter {
		case 'l':
			lArg, hasL = p.Arg, true
		case 'b':
			bArg, hasB = p.Arg, true
		case 'a':
			aArg, hasA = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	if hasL && hasB {
		return diag.ConflictingOptions()
	}
	width := int64(2)
	if hasA {
		v, ok := numconv.ParsePositive(aArg)
		if !ok {
			return diag.InvalidNumber(aArg)
		}
		width = v
	}
	sizeArg := "1000"
	if hasB {
		sizeArg = bArg
	} else if hasL {
		sizeArg = lArg
	}
	size, ok := numconv.ParsePositive(sizeArg)
	if !ok {
		return diag.InvalidNumber(sizeArg)
	}
	ops := p.Operands()
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	op, prefix := "-", "x"
	if len(ops) > 0 {
		op = ops[0]
	}
	if len(ops) > 1 {
		prefix = ops[1]
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	for k := int64(0); len(data) > 0; k++ {
		n := pieceLen(data, size, hasB)
		sfx, ok := suffix(k, width)
		if !ok {
			diag.Print("output file suffixes exhausted")
			return 2
		}
		name := prefix + sfx
		if err := stream.WriteFile(name, data[:n]); err != nil {
			diag.FileError(name, err)
			return 2
		}
		data = data[n:]
	}
	return 0
}

// pieceLen is the length of the next piece: size bytes, or size lines.
func pieceLen(data []byte, size int64, byBytes bool) int {
	if byBytes {
		return int(min(size, int64(len(data))))
	}
	n := 0
	for k := int64(0); k < size && n < len(data); k++ {
		i := bytes.IndexByte(data[n:], '\n')
		if i < 0 {
			return len(data)
		}
		n += i + 1
	}
	return n
}
