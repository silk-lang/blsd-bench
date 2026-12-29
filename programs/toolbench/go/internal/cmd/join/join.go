// Package join implements join [-t SEP] [-1 FIELD] [-2 FIELD] [-a N] [-v N]
// FILE1 FILE2 (spec/standard.md).
package join

import (
	"bytes"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// record is a line split into its join key and its other fields.
type record struct {
	key  []byte
	rest [][]byte
}

func isBlank(c byte) bool { return c == ' ' || c == '\t' }

// blankFields splits s into maximal runs of non-blank bytes.
func blankFields(s []byte) [][]byte {
	var out [][]byte
	for i := 0; ; {
		for i < len(s) && isBlank(s[i]) {
			i++
		}
		if i == len(s) {
			return out
		}
		j := i
		for j < len(s) && !isBlank(s[j]) {
			j++
		}
		out = append(out, s[i:j])
		i = j
	}
}

func Main(args []string) int {
	p := opts.New(args, "t:1:2:a:v:")
	all, ok := p.All()
	if !ok {
		return 2
	}
	sep := -1
	field := [2]int64{1, 1}
	var unpaired, only [2]bool
	anyOnly := false
	for _, o := range all {
		switch o.Letter {
		case 't':
			if len(o.Arg) != 1 {
				return diag.InvalidArgument(o.Arg)
			}
			sep = int(o.Arg[0])
		case '1', '2':
			v, ok := numconv.ParsePositive(o.Arg)
			if !ok {
				return diag.InvalidNumber(o.Arg)
			}
			field[o.Letter-'1'] = v
		default:
			if o.Arg != "1" && o.Arg != "2" {
				return diag.InvalidArgument(o.Arg)
			}
			if o.Letter == 'a' {
				unpaired[o.Arg[0]-'1'] = true
			} else {
				only[o.Arg[0]-'1'] = true
				anyOnly = true
			}
		}
	}
	operands := p.Operands()
	if len(operands) < 2 {
		return diag.MissingOperand()
	}
	if len(operands) > 2 {
		return diag.ExtraOperand(operands[2])
	}
	for k := range unpaired {
		unpaired[k] = unpaired[k] || only[k]
	}
	osep := []byte{' '}
	if sep >= 0 {
		osep = []byte{byte(sep)}
	}
	var recs [2][]record
	for k, op := range operands {
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		for _, line := range lines.Contents(data) {
			var fs [][]byte
			if sep >= 0 {
				fs = bytes.Split(line, osep)
			} else {
				fs = blankFields(line)
			}
			var r record
			if f := field[k]; int64(len(fs)) >= f {
				r.key = fs[f-1]
				r.rest = append(append(r.rest, fs[:f-1]...), fs[f:]...)
			} else {
				r.rest = fs
			}
			recs[k] = append(recs[k], r)
		}
	}
	put := func(key []byte, rest ...[][]byte) {
		stream.Write(key)
		for _, fs := range rest {
			for _, f := range fs {
				stream.Write(osep)
				stream.Write(f)
			}
		}
		stream.WriteByte('\n')
	}
	// group returns the end of the run of records with the key of rs[0].
	group := func(rs []record) int {
		e := 1
		for e < len(rs) && bytes.Equal(rs[e].key, rs[0].key) {
			e++
		}
		return e
	}
	putAll := func(k int, rs []record) {
		if unpaired[k] {
			for _, r := range rs {
				put(r.key, r.rest)
			}
		}
	}
	a, b := recs[0], recs[1]
	for len(a) > 0 && len(b) > 0 {
		switch c := bytes.Compare(a[0].key, b[0].key); {
		case c < 0:
			e := group(a)
			putAll(0, a[:e])
			a = a[e:]
		case c > 0:
			e := group(b)
			putAll(1, b[:e])
			b = b[e:]
		default:
			ea, eb := group(a), group(b)
			if !anyOnly {
				for _, ra := range a[:ea] {
					for _, rb := range b[:eb] {
						put(ra.key, ra.rest, rb.rest)
					}
				}
			}
			a, b = a[ea:], b[eb:]
		}
	}
	putAll(0, a)
	putAll(1, b)
	return 0
}
