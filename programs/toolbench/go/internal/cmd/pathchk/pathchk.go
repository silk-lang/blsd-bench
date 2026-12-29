// Package pathchk implements pathchk [-p] PATH... (spec/full.md): lexical
// checks only.
package pathchk

import (
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
)

func portable(c byte) bool {
	return c >= 'A' && c <= 'Z' || c >= 'a' && c <= 'z' || c >= '0' && c <= '9' ||
		c == '.' || c == '_' || c == '-' || c == '/'
}

// problem returns the first failing check of path, or "".
func problem(path string, posix bool) string {
	if path == "" {
		return "empty file name"
	}
	maxPath, maxName := 4095, 255
	if posix {
		maxPath, maxName = 255, 14
	}
	if len(path) > maxPath {
		return path + ": name too long"
	}
	for _, c := range strings.Split(path, "/") {
		if len(c) > maxName {
			return path + ": component too long"
		}
	}
	if posix {
		for i := 0; i < len(path); i++ {
			if !portable(path[i]) {
				return path + ": nonportable character"
			}
		}
	}
	return ""
}

func Main(args []string) int {
	posix := false
	p := opts.New(args, "p")
	for p.Next() {
		posix = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	status := 0
	for _, path := range ops {
		if msg := problem(path, posix); msg != "" {
			diag.Print(msg)
			status = 1
		}
	}
	return status
}
