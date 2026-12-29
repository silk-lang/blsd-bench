// Package diag writes the one-line diagnostics of spec/m1.md section 4.
// Every line goes to stderr in a single write.
package diag

import (
	"os"
	"strconv"
)

// Exit codes (spec/m1.md section 4).
const (
	ExitUsage       = 2
	ExitInput       = 3
	ExitIO          = 4
	ExitUnsupported = 5
	ExitGuard       = 6
)

func line(s string) {
	_, _ = os.Stderr.WriteString("imgb: error: " + s + "\n")
}

// Usage reports a usage error; msg and arg are concatenated.
func Usage(msg, arg string) int {
	line("usage: " + msg + arg)
	return ExitUsage
}

// Input reports an invalid input file.
func Input(path, msg string) int {
	line("input: " + path + ": " + msg)
	return ExitInput
}

// IO reports "cannot read" or "cannot write".
func IO(path, what string) int {
	line("io: " + path + ": " + what)
	return ExitIO
}

// Unsupported reports a missing vector implementation.
func Unsupported(command string) int {
	line("unsupported: --impl vector for " + command)
	return ExitUnsupported
}

// Guard reports a changed guard byte (--test-layout).
func Guard(buffer string, index int) int {
	line("guard: " + buffer + " byte " + strconv.Itoa(index) + " changed")
	return ExitGuard
}
