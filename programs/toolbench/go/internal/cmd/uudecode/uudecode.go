// Package uudecode implements uudecode [-o OUTFILE] [FILE] (spec/full.md).
package uudecode

import (
	"bytes"
	"os"

	"toolb/internal/lib/archive"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func dec(c byte) byte { return (c - 32) & 63 }

// decode returns the mode, name and data of the first encoded file.
func decode(data []byte) (uint32, string, []byte, bool) {
	ls := lines.Contents(data)
	k := 0
	var mode uint32
	var name string
	for ; k < len(ls); k++ {
		rest, ok := bytes.CutPrefix(ls[k], []byte("begin "))
		if !ok {
			continue
		}
		m, n, ok := bytes.Cut(rest, []byte(" "))
		if !ok || len(m) == 0 || len(n) == 0 {
			continue
		}
		valid := true
		mode = 0
		for _, c := range m {
			if c < '0' || c > '7' {
				valid = false
				break
			}
			mode = mode*8 + uint32(c-'0')
		}
		if valid {
			name = string(n)
			break
		}
	}
	if k == len(ls) {
		return 0, "", nil, false
	}
	var out []byte
	for k++; k < len(ls); k++ {
		l := ls[k]
		if string(l) == "end" {
			return mode, name, out, true
		}
		if len(l) == 0 {
			continue
		}
		n := int(dec(l[0]))
		need := (n + 2) / 3 * 4
		if len(l)-1 < need {
			return 0, "", nil, false
		}
		var group []byte
		for g := 0; g < need; g += 4 {
			a, b, c, d := dec(l[1+g]), dec(l[2+g]), dec(l[3+g]), dec(l[4+g])
			group = append(group, a<<2|b>>4, b<<4|c>>2, c<<6|d)
		}
		out = append(out, group[:n]...)
	}
	return 0, "", nil, false
}

func Main(args []string) int {
	outArg, hasO := "", false
	p := opts.New(args, "o:")
	for p.Next() {
		outArg, hasO = p.Arg, true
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
	mode, name, out, ok := decode(data)
	if !ok || !hasO && archive.Unsafe(name) {
		return diag.DataError(op)
	}
	if hasO && outArg == "-" {
		stream.Write(out)
		return 0
	}
	target := name
	if hasO {
		target = outArg
	}
	if err := stream.WriteFile(target, out); err != nil {
		diag.FileError(target, err)
		return 2
	}
	if err := os.Chmod(target, os.FileMode(mode&0o777)); err != nil {
		diag.FileError(target, err)
		return 2
	}
	return 0
}
