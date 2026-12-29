// Package wc implements wc [-lwc] [FILE] (spec/m1.md).
package wc

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// space marks the six ASCII whitespace bytes.
var space = [256]bool{' ': true, '\t': true, '\n': true, '\v': true, '\f': true, '\r': true}

func Main(args []string) int {
	var want [3]bool // lines, words, bytes
	p := opts.New(args, "lwc")
	for p.Next() {
		switch p.Letter {
		case 'l':
			want[0] = true
		case 'w':
			want[1] = true
		case 'c':
			want[2] = true
		}
	}
	if p.Failed() {
		return 2
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	if want == [3]bool{} {
		want = [3]bool{true, true, true}
	}
	f, err := stream.Open(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	defer stream.Close(f)
	var counts [3]uint64
	inWord := false
	buf := make([]byte, stream.BufSize)
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		if n == 0 {
			break
		}
		counts[2] += uint64(n)
		for _, b := range buf[:n] {
			if b == '\n' {
				counts[0]++
			}
			if space[b] {
				inWord = false
			} else if !inWord {
				inWord = true
				counts[1]++
			}
		}
	}
	first := true
	for i, v := range counts {
		if !want[i] {
			continue
		}
		if !first {
			stream.WriteByte(' ')
		}
		stream.WriteUint(v)
		first = false
	}
	if len(p.Operands()) == 1 {
		stream.WriteByte(' ')
		stream.WriteString(op)
	}
	stream.WriteByte('\n')
	return 0
}
