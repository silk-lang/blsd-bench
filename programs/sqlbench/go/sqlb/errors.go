// Package sqlb is the Go implementation of sqlbench (spec/m1.md).
package sqlb

import "fmt"

// Error is a failure with the exit code required by the spec: 1 for query
// errors and 2 for usage, I/O, CSV and format errors.
type Error struct {
	Code int
	Msg  string
}

func (e *Error) Error() string { return e.Msg }

func fail(code int, format string, args ...any) *Error {
	return &Error{Code: code, Msg: fmt.Sprintf(format, args...)}
}
