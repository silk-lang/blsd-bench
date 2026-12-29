// Package fmt implements fmt [-w WIDTH] [FILE] (spec/standard.md).
package fmt

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func isBlank(c byte) bool { return c == ' ' || c == '\t' }

func blankOnly(s []byte) bool {
	for _, c := range s {
		if !isBlank(c) {
			return false
		}
	}
	return true
}

func Main(args []string) int {
	wArg, hasW := "", false
	p := opts.New(args, "w:")
	for p.Next() {
		wArg, hasW = p.Arg, true
	}
	if p.Failed() {
		return 2
	}
	width := int64(75)
	if hasW {
		v, ok := numconv.ParsePositive(wArg)
		if !ok {
			return diag.InvalidNumber(wArg)
		}
		width = v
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
	var cur []byte // the output line being filled; nil between paragraphs
	var indent []byte
	flush := func() {
		if cur != nil {
			stream.Write(cur)
			stream.WriteByte('\n')
			cur = nil
		}
	}
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		if blankOnly(content) {
			flush()
			stream.WriteByte('\n')
			continue
		}
		if cur == nil {
			k := 0
			for isBlank(content[k]) {
				k++
			}
			indent = append(indent[:0], content[:k]...)
		}
		for i := 0; i < len(content); {
			for i < len(content) && isBlank(content[i]) {
				i++
			}
			j := i
			for j < len(content) && !isBlank(content[j]) {
				j++
			}
			if i == j {
				break
			}
			word := content[i:j]
			switch {
			case cur == nil:
				cur = append(append([]byte{}, indent...), word...)
			case int64(len(cur)+1+len(word)) <= width:
				cur = append(append(cur, ' '), word...)
			default:
				stream.Write(cur)
				stream.WriteByte('\n')
				cur = append(append(cur[:0], indent...), word...)
			}
			i = j
		}
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	flush()
	return 0
}
