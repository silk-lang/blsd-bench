// Package csplit implements csplit [-f PREFIX] [-n DIGITS] FILE PATTERN...
// (spec/standard.md).
package csplit

import (
	"bytes"
	"os"
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// pattern is a line number (n > 0) or a literal /TEXT/.
type pattern struct {
	n    int64
	text []byte
	arg  string
}

func Main(args []string) int {
	prefix, nArg, hasN := "xx", "", false
	p := opts.New(args, "f:n:")
	for p.Next() {
		switch p.Letter {
		case 'f':
			prefix = p.Arg
		case 'n':
			nArg, hasN = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	digits := int64(2)
	if hasN {
		v, ok := numconv.ParsePositive(nArg)
		if !ok {
			return diag.InvalidNumber(nArg)
		}
		digits = v
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	var pats []pattern
	for _, a := range ops[1:] {
		if v, ok := numconv.ParsePositive(a); ok {
			pats = append(pats, pattern{n: v, arg: a})
		} else if len(a) >= 2 && a[0] == '/' && a[len(a)-1] == '/' {
			pats = append(pats, pattern{text: []byte(a[1 : len(a)-1]), arg: a})
		} else {
			return diag.InvalidArgument(a)
		}
	}
	data, err := stream.ReadFile(ops[0])
	if err != nil {
		diag.FileError(ops[0], err)
		return 2
	}
	// starts[k] is the byte offset of line k; starts[len] is the end.
	starts := []int{0}
	for off := 0; off < len(data); {
		i := bytes.IndexByte(data[off:], '\n')
		if i < 0 {
			off = len(data)
		} else {
			off += i + 1
		}
		starts = append(starts, off)
	}
	nlines := int64(len(starts) - 1)
	var created []string
	emit := func(from, to int64) bool {
		num := strconv.FormatInt(int64(len(created)), 10)
		name := prefix
		for k := int64(len(num)); k < digits; k++ {
			name += "0"
		}
		name += num
		piece := data[starts[from]:starts[to]]
		if err := stream.WriteFile(name, piece); err != nil {
			diag.FileError(name, err)
			return false
		}
		created = append(created, name)
		stream.WriteUint(uint64(len(piece)))
		stream.WriteByte('\n')
		return true
	}
	fail := func(msg string) int {
		for _, name := range created {
			os.Remove(name)
		}
		diag.Print(msg)
		return 2
	}
	pos := int64(0)
	for idx, pat := range pats {
		if pat.n > 0 {
			t := pat.n - 1
			if t < pos || t > nlines || t == pos && idx > 0 {
				return fail(pat.arg + ": line number out of range")
			}
			if !emit(pos, t) {
				return 2
			}
			pos = t
			continue
		}
		i := pos
		if idx > 0 {
			i++
		}
		for i < nlines && !bytes.Contains(lines.Content(data[starts[i]:starts[i+1]]), pat.text) {
			i++
		}
		if i >= nlines {
			return fail(pat.arg + ": match not found")
		}
		if !emit(pos, i) {
			return 2
		}
		pos = i
	}
	if !emit(pos, nlines) {
		return 2
	}
	return 0
}
