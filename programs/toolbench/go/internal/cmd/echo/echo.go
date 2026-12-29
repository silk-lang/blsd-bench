// Package echo implements echo [-n]... [ARG]... (spec/standard.md).
package echo

import "toolb/internal/lib/stream"

func Main(args []string) int {
	i := 1
	for i < len(args) && args[i] == "-n" {
		i++
	}
	for k, a := range args[i:] {
		if k > 0 {
			stream.WriteByte(' ')
		}
		stream.WriteString(a)
	}
	if i == 1 {
		stream.WriteByte('\n')
	}
	return 0
}
