// Package test_ implements test EXPRESSION (spec/standard.md). Option
// parsing does not apply.
package test_

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
)

// usageError carries the exit status of a reported usage error.
type usageError struct{}

func isUnary(op string) bool {
	switch op {
	case "-e", "-f", "-d", "-h", "-L", "-p", "-s", "-n", "-z":
		return true
	}
	return false
}

func isBinary(op string) bool {
	switch op {
	case "=", "!=", "-eq", "-ne", "-lt", "-le", "-gt", "-ge":
		return true
	}
	return false
}

func unary(op, x string) bool {
	switch op {
	case "-n":
		return x != ""
	case "-z":
		return x == ""
	case "-h", "-L":
		info, err := fsx.Lstat(x)
		return err == nil && info.IsLink()
	}
	info, err := fsx.Stat(x)
	if err != nil {
		return false
	}
	switch op {
	case "-f":
		return info.IsReg()
	case "-d":
		return info.IsDir()
	case "-p":
		return info.IsFifo()
	case "-s":
		return info.Size > 0
	}
	return true // -e
}

func integer(s string) int64 {
	v, ok := numconv.ParseInt(s)
	if !ok {
		diag.InvalidNumber(s)
		panic(usageError{})
	}
	return v
}

func binary(x, op, y string) bool {
	switch op {
	case "=":
		return x == y
	case "!=":
		return x != y
	}
	a, b := integer(x), integer(y)
	switch op {
	case "-eq":
		return a == b
	case "-ne":
		return a != b
	case "-lt":
		return a < b
	case "-le":
		return a <= b
	case "-gt":
		return a > b
	}
	return a >= b // -ge
}

func fail(report func(string) int, arg string) bool {
	report(arg)
	panic(usageError{})
}

// eval applies the POSIX rules by argument count.
func eval(a []string) bool {
	switch len(a) {
	case 0:
		return false
	case 1:
		return a[0] != ""
	case 2:
		switch {
		case a[0] == "!":
			return !eval(a[1:])
		case isUnary(a[0]):
			return unary(a[0], a[1])
		}
		return fail(diag.InvalidArgument, a[0])
	case 3:
		switch {
		case isBinary(a[1]):
			return binary(a[0], a[1], a[2])
		case a[0] == "!":
			return !eval(a[1:])
		case a[0] == "(" && a[2] == ")":
			return eval(a[1:2])
		}
		return fail(diag.InvalidArgument, a[1])
	case 4:
		switch {
		case a[0] == "!":
			return !eval(a[1:])
		case a[0] == "(" && a[3] == ")":
			return eval(a[1:3])
		}
		return fail(diag.InvalidArgument, a[0])
	}
	return fail(diag.ExtraOperand, a[4])
}

func Main(args []string) (status int) {
	defer func() {
		if r := recover(); r != nil {
			if _, ok := r.(usageError); !ok {
				panic(r)
			}
			status = 2
		}
	}()
	if eval(args[1:]) {
		return 0
	}
	return 1
}
