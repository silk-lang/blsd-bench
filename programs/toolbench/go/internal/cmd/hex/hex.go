// Package hex implements hex [-d] [FILE] (spec/small.md).
package hex

import (
	"toolb/internal/lib/codec"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

const lineBytes = 32 // input bytes per output line

func isSpace(c byte) bool {
	return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'
}

func Main(args []string) int {
	decode := false
	p := opts.New(args, "d")
	for p.Next() {
		decode = true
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
	if decode {
		data, err := stream.ReadAll(f)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		digits := data[:0]
		for _, c := range data {
			if !isSpace(c) {
				digits = append(digits, c)
			}
		}
		out, ok := codec.HexDecode(nil, digits)
		if !ok {
			return diag.DataError(op)
		}
		stream.Write(out)
		return 0
	}
	buf := make([]byte, stream.BufSize)
	var text []byte
	col := 0 // input bytes on the current output line
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			break
		}
		for in := buf[:n]; len(in) > 0; {
			k := min(len(in), lineBytes-col)
			text = codec.HexEncode(text[:0], in[:k])
			stream.Write(text)
			in = in[k:]
			if col += k; col == lineBytes {
				stream.WriteByte('\n')
				col = 0
			}
		}
	}
	if col > 0 {
		stream.WriteByte('\n')
	}
	return 0
}
