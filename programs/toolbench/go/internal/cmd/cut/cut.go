// Package cut implements cut -b LIST | -f LIST [-d SEP] [-s] [FILE]
// (spec/small.md).
package cut

import (
	"bytes"
	"slices"
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// span is a 1-based inclusive range of positions.
type span struct{ lo, hi int64 }

const open = int64(1<<63 - 1) // hi of "N-"

// parseList returns the ranges of LIST sorted and merged, or false.
func parseList(s string) ([]span, bool) {
	if s == "" {
		return nil, false
	}
	var spans []span
	for _, part := range strings.Split(s, ",") {
		a, b, isRange := strings.Cut(part, "-")
		if !isRange {
			n, ok := numconv.ParsePositive(part)
			if !ok {
				return nil, false
			}
			spans = append(spans, span{n, n})
			continue
		}
		if a == "" && b == "" {
			return nil, false
		}
		sp := span{1, open}
		var ok bool
		if a != "" {
			if sp.lo, ok = numconv.ParsePositive(a); !ok {
				return nil, false
			}
		}
		if b != "" {
			if sp.hi, ok = numconv.ParsePositive(b); !ok || sp.lo > sp.hi {
				return nil, false
			}
		}
		spans = append(spans, sp)
	}
	slices.SortFunc(spans, func(x, y span) int {
		switch {
		case x.lo < y.lo:
			return -1
		case x.lo > y.lo:
			return 1
		}
		return 0
	})
	merged := spans[:1]
	for _, sp := range spans[1:] {
		last := &merged[len(merged)-1]
		if last.hi == open || sp.lo <= last.hi+1 {
			last.hi = max(last.hi, sp.hi)
		} else {
			merged = append(merged, sp)
		}
	}
	return merged, true
}

func Main(args []string) int {
	var bArg, fArg, dArg string
	var hasB, hasF, hasD, onlyDelimited bool
	p := opts.New(args, "b:f:d:s")
	for p.Next() {
		switch p.Letter {
		case 'b':
			bArg, hasB = p.Arg, true
		case 'f':
			fArg, hasF = p.Arg, true
		case 'd':
			dArg, hasD = p.Arg, true
		case 's':
			onlyDelimited = true
		}
	}
	if p.Failed() {
		return 2
	}
	if hasB && hasF {
		return diag.ConflictingOptions()
	}
	if !hasB && !hasF {
		return diag.MissingOption()
	}
	listArg := fArg
	if hasB {
		listArg = bArg
	}
	spans, ok := parseList(listArg)
	if !ok {
		return diag.InvalidArgument(listArg)
	}
	sep := byte('\t')
	if hasD {
		if len(dArg) != 1 {
			return diag.InvalidArgument(dArg)
		}
		sep = dArg[0]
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
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		content := lines.Content(line)
		switch {
		case hasB:
			n := int64(len(content))
			for _, sp := range spans {
				if sp.lo > n {
					break
				}
				stream.Write(content[sp.lo-1 : min(sp.hi, n)])
			}
		case bytes.IndexByte(content, sep) < 0:
			if onlyDelimited {
				continue
			}
			stream.Write(content)
		default:
			cutFields(content, sep, spans)
		}
		stream.WriteByte('\n')
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	return 0
}

// cutFields writes the selected fields of content joined by sep.
func cutFields(content []byte, sep byte, spans []span) {
	first := true
	k := 0 // current span
	for i := int64(1); k < len(spans); i++ {
		j := bytes.IndexByte(content, sep)
		field := content
		if j >= 0 {
			field = content[:j]
		}
		for k < len(spans) && spans[k].hi < i {
			k++
		}
		if k < len(spans) && spans[k].lo <= i {
			if !first {
				stream.WriteByte(sep)
			}
			stream.Write(field)
			first = false
		}
		if j < 0 {
			break
		}
		content = content[j+1:]
	}
}
