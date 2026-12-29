// Package diag writes diagnostics (spec/m1.md 1.4): every line is
// "toolb: " + text + LF, written to stderr with one write.
package diag

import (
	"errors"
	"syscall"
)

const prefix = "toolb: "

var command = "toolb"

// SetCommand sets the CMD part of later diagnostics.
func SetCommand(name string) { command = name }

// Command returns the current command name.
func Command() string { return command }

// emit writes "toolb: " + parts... + LF as one line. Errors are ignored:
// there is nowhere left to report them.
func emit(parts ...string) {
	write(append([]string{prefix}, parts...))
}

// Raw prints TEXT and LF on stderr without any prefix (verbose names and
// dd statistics).
func Raw(text string) { write([]string{text}) }

func write(parts []string) {
	n := 1
	for _, p := range parts {
		n += len(p)
	}
	line := make([]byte, 0, n)
	for _, p := range parts {
		line = append(line, p...)
	}
	line = append(line, '\n')
	for len(line) > 0 {
		w, err := syscall.Write(2, line)
		if err == syscall.EINTR {
			continue
		}
		if err != nil || w <= 0 {
			return
		}
		line = line[w:]
	}
}

// Plain prints "toolb: TEXT".
func Plain(text string) { emit(text) }

// Print prints "toolb: CMD: TEXT".
func Print(text string) { emit(command, ": ", text) }

// Usage prints "toolb: CMD: MSG" + ARG (for example "invalid number: " and
// the offending bytes) and returns exit status 2.
func Usage(msg, arg string) int {
	emit(command, ": ", msg, arg)
	return 2
}

// InvalidNumber reports "invalid number: X" and returns 2.
func InvalidNumber(x string) int { return Usage("invalid number: ", x) }

// InvalidArgument reports "invalid argument: X" and returns 2.
func InvalidArgument(x string) int { return Usage("invalid argument: ", x) }

// ExtraOperand reports "extra operand: X" and returns 2.
func ExtraOperand(x string) int { return Usage("extra operand: ", x) }

// MissingOperand reports "missing operand" and returns 2.
func MissingOperand() int { return Usage("missing operand", "") }

// ConflictingOptions reports "conflicting options" and returns 2.
func ConflictingOptions() int { return Usage("conflicting options", "") }

// MissingOption reports "missing option" and returns 2.
func MissingOption() int { return Usage("missing option", "") }

// DataError reports "toolb: CMD: OPERAND: invalid input" and returns 2.
func DataError(operand string) int {
	emit(command, ": ", operand, ": invalid input")
	return 2
}

// FileError prints "toolb: CMD: OPERAND: REASON" for err.
func FileError(operand string, err error) {
	emit(command, ": ", operand, ": ", Reason(err))
}

// Reason maps an error to the fixed REASON table.
func Reason(err error) string {
	var e syscall.Errno
	if !errors.As(err, &e) {
		return "Input/output error"
	}
	switch e {
	case syscall.ENOENT:
		return "No such file or directory"
	case syscall.ENOTDIR:
		return "Not a directory"
	case syscall.EISDIR:
		return "Is a directory"
	case syscall.EACCES, syscall.EPERM:
		return "Permission denied"
	case syscall.EEXIST:
		return "File exists"
	case syscall.ENOTEMPTY:
		return "Directory not empty"
	}
	return "Input/output error"
}
