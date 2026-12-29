// Package base64 implements base64 [-d] [-w COLS] [FILE] (spec/small.md).
package base64

import (
	"toolb/internal/lib/codec"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	decode, wArg, hasW := false, "", false
	p := opts.New(args, "dw:")
	for p.Next() {
		switch p.Letter {
		case 'd':
			decode = true
		case 'w':
			wArg, hasW = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	cols := int64(76)
	if hasW {
		v, ok := numconv.ParseCount(wArg)
		if !ok {
			return diag.InvalidNumber(wArg)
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
	if decode {
		data, err := stream.ReadAll(f)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		chars := data[:0] // filter in place: LF and CR are ignored
		for _, c := range data {
			if c != '\n' && c != '\r' {
				chars = append(chars, c)
			}
		}
		out, ok := codec.Base64Decode(nil, chars)
		if !ok {
			return diag.DataError(op)
		}
		stream.Write(out)
		return 0
	}
	// Encode in multiples of 3 input bytes, carrying the remainder.
	w := stream.Wrapper{Cols: cols}
	buf := make([]byte, stream.BufSize)
	var text []byte
	carry := 0
	for {
		n, err := stream.Read(f, buf[carry:])
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			break
		}
		n += carry
		whole := n - n%3
		text = codec.Base64Encode(text[:0], buf[:whole])
		w.Write(text)
		carry = copy(buf, buf[whole:n])
	}
	w.Write(codec.Base64Encode(text[:0], buf[:carry]))
	w.End()
	return 0
}
