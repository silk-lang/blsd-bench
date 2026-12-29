// Package shuf implements shuf [-n COUNT] [-s SEED] [-i LO-HI | FILE]
// (spec/full.md): Fisher–Yates driven by SplitMix64.
package shuf

import (
	"strconv"
	"strings"
	"time"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type splitmix struct{ s uint64 }

func (g *splitmix) next() uint64 {
	g.s += 0x9E3779B97F4A7C15
	z := g.s
	z = (z ^ z>>30) * 0xBF58476D1CE4E5B9
	z = (z ^ z>>27) * 0x94D049BB133111EB
	return z ^ z>>31
}

func Main(args []string) int {
	var nArg, sArg, iArg string
	var hasN, hasS, hasI bool
	p := opts.New(args, "n:s:i:")
	for p.Next() {
		switch p.Letter {
		case 'n':
			nArg, hasN = p.Arg, true
		case 's':
			sArg, hasS = p.Arg, true
		case 'i':
			iArg, hasI = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	count := int64(-1)
	if hasN {
		v, ok := numconv.ParseCount(nArg)
		if !ok {
			return diag.InvalidNumber(nArg)
		}
		count = v
	}
	seed := uint64(time.Now().UnixNano())
	if hasS {
		v, ok := numconv.ParseCount(sArg)
		if !ok {
			return diag.InvalidNumber(sArg)
		}
		seed = uint64(v)
	}
	ops := p.Operands()
	var items []string
	if hasI {
		a, b, ok := strings.Cut(iArg, "-")
		lo, ok1 := numconv.ParseCount(a)
		hi, ok2 := numconv.ParseCount(b)
		if !ok || !ok1 || !ok2 || lo > hi {
			return diag.InvalidArgument(iArg)
		}
		if len(ops) > 0 {
			return diag.ExtraOperand(ops[0])
		}
		for v := lo; v <= hi; v++ {
			items = append(items, strconv.FormatInt(v, 10))
		}
	} else {
		op, ok := opts.Single(ops)
		if !ok {
			return 2
		}
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		for _, l := range lines.Contents(data) {
			items = append(items, string(l))
		}
	}
	g := &splitmix{seed}
	for i := len(items) - 1; i >= 1; i-- {
		j := g.next() % uint64(i+1)
		items[i], items[j] = items[j], items[i]
	}
	if count >= 0 && count < int64(len(items)) {
		items = items[:count]
	}
	for _, it := range items {
		stream.WriteString(it + "\n")
	}
	return 0
}
