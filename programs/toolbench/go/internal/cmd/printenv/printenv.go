// Package printenv implements printenv [NAME]... (spec/full.md).
package printenv

import (
	"os"
	"strings"

	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	env := os.Environ()
	names := p.Operands()
	if len(names) == 0 {
		for _, kv := range env {
			stream.WriteString(kv + "\n")
		}
		return 0
	}
	status := 0
	for _, name := range names {
		found := false
		for _, kv := range env {
			if k, v, ok := strings.Cut(kv, "="); ok && k == name {
				stream.WriteString(v + "\n")
				found = true
				break
			}
		}
		if !found {
			status = 1
		}
	}
	return status
}
