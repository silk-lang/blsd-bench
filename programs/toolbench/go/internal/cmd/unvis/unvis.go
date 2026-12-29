// Package unvis implements unvis [FILE] (spec/full.md).
package unvis

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

var cStyle = map[byte]byte{'a': 0x07, 'b': 0x08, 'f': 0x0C, 'v': 0x0B, 'r': 0x0D, '\\': '\\'}

func isOctal(c byte) bool { return c >= '0' && c <= '7' }

func decode(data []byte) ([]byte, bool) {
	out := make([]byte, 0, len(data))
	for i := 0; i < len(data); i++ {
		c := data[i]
		if c != '\\' {
			out = append(out, c)
			continue
		}
		if i+1 == len(data) {
			return nil, false
		}
		if e, ok := cStyle[data[i+1]]; ok {
			out = append(out, e)
			i++
			continue
		}
		if i+3 < len(data) && isOctal(data[i+1]) && isOctal(data[i+2]) && isOctal(data[i+3]) {
			v := int(data[i+1]-'0')<<6 | int(data[i+2]-'0')<<3 | int(data[i+3]-'0')
			if v > 0o377 {
				return nil, false
			}
			out = append(out, byte(v))
			i += 3
			continue
		}
		return nil, false
	}
	return out, true
}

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
	out, ok := decode(data)
	if !ok {
		return diag.DataError(op)
	}
	stream.Write(out)
	return 0
}
