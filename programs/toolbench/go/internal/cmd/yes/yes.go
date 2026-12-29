// Package yes implements yes [STRING]... (spec/standard.md): it writes
// until standard output breaks (SIGPIPE ends the process).
package yes

import (
	"bytes"
	"strings"

	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	line := "y\n"
	if len(args) > 1 {
		line = strings.Join(args[1:], " ") + "\n"
	}
	chunk := bytes.Repeat([]byte(line), max(1, 8192/len(line)))
	for {
		stream.Write(chunk)
	}
}
