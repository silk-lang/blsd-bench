// Package tr implements tr [-ds] SET1 [SET2] (spec/small.md).
package tr

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// atom is one byte of a SET after escapes; dash marks an unescaped '-',
// which can form a range.
type atom struct {
	b    byte
	dash bool
}

func isOctal(c byte) bool { return c >= '0' && c <= '7' }

func atoms(s string) []atom {
	var out []atom
	for i := 0; i < len(s); {
		c := s[i]
		if c != '\\' || i+1 == len(s) {
			out = append(out, atom{c, c == '-'})
			i++
			continue
		}
		switch e := s[i+1]; {
		case e == '\\':
			out = append(out, atom{'\\', false})
			i += 2
		case e == 'n':
			out = append(out, atom{'\n', false})
			i += 2
		case e == 't':
			out = append(out, atom{'\t', false})
			i += 2
		case isOctal(e):
			// Up to 3 digits; drop the third if the value exceeds 0377.
			j, v := i+1, 0
			for j < len(s) && j < i+4 && isOctal(s[j]) {
				v = v*8 + int(s[j]-'0')
				j++
			}
			if v > 255 {
				j--
				v /= 8
			}
			out = append(out, atom{byte(v), false})
			i = j
		default:
			// A backslash before any other byte stands for itself.
			out = append(out, atom{'\\', false})
			i++
		}
	}
	return out
}

// parseSet expands escapes and ranges into the bytes of SET.
func parseSet(s string) ([]byte, bool) {
	as := atoms(s)
	var out []byte
	for k := 0; k < len(as); {
		if k+2 < len(as) && as[k+1].dash {
			lo, hi := as[k].b, as[k+2].b
			if hi < lo {
				return nil, false
			}
			for c := int(lo); c <= int(hi); c++ {
				out = append(out, byte(c))
			}
			k += 3
			continue
		}
		out = append(out, as[k].b)
		k++
	}
	return out, true
}

func Main(args []string) int {
	var del, squeeze bool
	p := opts.New(args, "ds")
	for p.Next() {
		switch p.Letter {
		case 'd':
			del = true
		case 's':
			squeeze = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	needs2 := del == squeeze // translate, or -ds
	maxOps := 2
	if del && !squeeze {
		maxOps = 1
	}
	if len(ops) < 1 || needs2 && len(ops) < 2 {
		return diag.MissingOperand()
	}
	if len(ops) > maxOps {
		return diag.ExtraOperand(ops[maxOps])
	}
	set1, ok := parseSet(ops[0])
	if !ok {
		return diag.InvalidArgument(ops[0])
	}
	var set2 []byte
	if len(ops) == 2 {
		if set2, ok = parseSet(ops[1]); !ok {
			return diag.InvalidArgument(ops[1])
		}
		if len(set2) == 0 && !del {
			return diag.InvalidArgument("")
		}
	}

	var table [256]byte
	for i := range table {
		table[i] = byte(i)
	}
	var deleted, squeezed [256]bool
	switch {
	case del:
		for _, c := range set1 {
			deleted[c] = true
		}
		for _, c := range set2 {
			squeezed[c] = true
		}
	case len(ops) == 2:
		for i, c := range set1 {
			table[c] = set2[min(i, len(set2)-1)]
		}
		for _, c := range set2 {
			squeezed[c] = true
		}
	default:
		for _, c := range set1 {
			squeezed[c] = true
		}
	}

	in, _ := stream.Open("-")
	buf := make([]byte, stream.BufSize)
	out := make([]byte, 0, stream.BufSize)
	last, haveLast := byte(0), false
	for {
		n, err := stream.Read(in, buf)
		if err != nil {
			diag.FileError("-", err)
			return 2
		}
		if n == 0 {
			break
		}
		out = out[:0]
		for _, c := range buf[:n] {
			if deleted[c] {
				continue
			}
			c = table[c]
			if squeeze && squeezed[c] && haveLast && last == c {
				continue
			}
			out = append(out, c)
			last, haveLast = c, true
		}
		stream.Write(out)
	}
	return 0
}
