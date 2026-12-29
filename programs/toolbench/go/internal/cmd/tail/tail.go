// Package tail implements tail [-n COUNT] [FILE] (spec/m1.md): a ring of
// the last COUNT lines.
package tail

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	nArg := "10"
	p := opts.New(args, "n:")
	for p.Next() {
		nArg = p.Arg
	}
	if p.Failed() {
		return 2
	}
	count, ok := numconv.ParseCount(nArg)
	if !ok {
		return diag.InvalidNumber(nArg)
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
	if count == 0 {
		return 0
	}
	// The ring grows up to COUNT slots, so memory follows the input, not
	// COUNT; slots keep their capacity when reused.
	var ring [][]byte
	next := 0 // slot of the oldest line once the ring is full
	r := lines.New(f)
	for {
		line, ok := r.Next()
		if !ok {
			break
		}
		if int64(len(ring)) < count {
			ring = append(ring, append([]byte(nil), line...))
			continue
		}
		ring[next] = append(ring[next][:0], line...)
		if next++; next == len(ring) {
			next = 0
		}
	}
	if r.Err != nil {
		diag.FileError(op, r.Err)
		return 2
	}
	for i := range ring {
		stream.Write(ring[(next+i)%len(ring)])
	}
	return 0
}
