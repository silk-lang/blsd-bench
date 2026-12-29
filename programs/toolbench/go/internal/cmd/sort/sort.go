// Package sort implements sort [-rnu] [-k FIELD] [-t SEP] [FILE]...
// (spec/small.md).
package sort

import (
	"bytes"
	"slices"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// number is the exact decimal value of a numeric key: integer digits
// without leading zeros, fraction digits without trailing zeros. Zero is
// never negative.
type number struct {
	neg       bool
	ipart, fp []byte
}

func isBlank(c byte) bool { return c == ' ' || c == '\t' }

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

func parseNumber(key []byte) number {
	i := 0
	for i < len(key) && isBlank(key[i]) {
		i++
	}
	var n number
	if i < len(key) && key[i] == '-' {
		n.neg = true
		i++
	}
	j := i
	for j < len(key) && isDigit(key[j]) {
		j++
	}
	n.ipart = bytes.TrimLeft(key[i:j], "0")
	if j < len(key) && key[j] == '.' {
		k := j + 1
		for k < len(key) && isDigit(key[k]) {
			k++
		}
		n.fp = bytes.TrimRight(key[j+1:k], "0")
	}
	if len(n.ipart) == 0 && len(n.fp) == 0 {
		n.neg = false
	}
	return n
}

func compareNumbers(a, b number) int {
	if a.neg != b.neg {
		if a.neg {
			return -1
		}
		return 1
	}
	c := len(a.ipart) - len(b.ipart)
	if c == 0 {
		c = bytes.Compare(a.ipart, b.ipart)
	}
	if c == 0 {
		c = bytes.Compare(a.fp, b.fp)
	}
	if a.neg {
		return -c
	}
	return c
}

// sortKey returns the key of content starting at field (1-based; 0 means
// the whole content), fields separated by sep or, if sep < 0, by blanks.
func sortKey(content []byte, field int64, sep int) []byte {
	if field == 0 {
		return content
	}
	if sep >= 0 {
		for k := int64(1); k < field; k++ {
			i := bytes.IndexByte(content, byte(sep))
			if i < 0 {
				return nil
			}
			content = content[i+1:]
		}
		return content
	}
	i := 0
	for k := int64(1); ; k++ {
		for i < len(content) && isBlank(content[i]) {
			i++
		}
		if i == len(content) {
			return nil
		}
		if k == field {
			return content[i:]
		}
		for i < len(content) && !isBlank(content[i]) {
			i++
		}
	}
}

type item struct {
	line, key []byte
	num       number
}

func Main(args []string) int {
	var reverse, numeric, unique bool
	var kArg, tArg string
	var hasK, hasT bool
	p := opts.New(args, "rnuk:t:")
	for p.Next() {
		switch p.Letter {
		case 'r':
			reverse = true
		case 'n':
			numeric = true
		case 'u':
			unique = true
		case 'k':
			kArg, hasK = p.Arg, true
		case 't':
			tArg, hasT = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	var field int64
	if hasK {
		v, ok := numconv.ParsePositive(kArg)
		if !ok {
			return diag.InvalidNumber(kArg)
		}
		field = v
	}
	sep := -1
	if hasT {
		if len(tArg) != 1 {
			return diag.InvalidArgument(tArg)
		}
		sep = int(tArg[0])
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	var items []item
	failed := false
	for _, op := range ops {
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			failed = true
			continue
		}
		for _, line := range lines.Contents(data) {
			it := item{line: line, key: sortKey(line, field, sep)}
			if numeric {
				it.num = parseNumber(it.key)
			}
			items = append(items, it)
		}
	}
	if failed {
		return 2
	}
	compareKeys := func(a, b *item) int {
		if numeric {
			return compareNumbers(a.num, b.num)
		}
		return bytes.Compare(a.key, b.key)
	}
	// A stable sort keeps input order among equal (key, content) pairs,
	// also when reversed.
	slices.SortStableFunc(items, func(a, b item) int {
		c := compareKeys(&a, &b)
		if c == 0 {
			c = bytes.Compare(a.line, b.line)
		}
		if reverse {
			return -c
		}
		return c
	})
	for i := range items {
		if unique && i > 0 && compareKeys(&items[i-1], &items[i]) == 0 {
			continue
		}
		stream.Write(items[i].line)
		stream.WriteByte('\n')
	}
	return 0
}
