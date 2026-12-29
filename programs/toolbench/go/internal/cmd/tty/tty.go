// Package tty implements tty [-s] (spec/full.md).
package tty

import (
	"os"
	"strconv"
	"syscall"
	"toolb/internal/lib/diag"
	"unsafe"

	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// isTerminal reports whether fd is a terminal (TCGETS succeeds).
func isTerminal(fd int) bool {
	var t syscall.Termios
	_, _, e := syscall.Syscall(syscall.SYS_IOCTL, uintptr(fd), syscall.TCGETS, uintptr(unsafe.Pointer(&t)))
	return e == 0
}

func Main(args []string) int {
	silent := false
	p := opts.New(args, "s")
	for p.Next() {
		silent = true
	}
	if p.Failed() {
		return 2
	}
	if ops := p.Operands(); len(ops) > 0 {
		return diag.ExtraOperand(ops[0])
	}
	if !isTerminal(0) {
		if !silent {
			stream.WriteString("not a tty\n")
		}
		return 1
	}
	if !silent {
		// ttyname(0): the target of /proc/self/fd/0.
		name, err := os.Readlink("/proc/self/fd/" + strconv.Itoa(0))
		if err != nil {
			name = "not a tty"
		}
		stream.WriteString(name + "\n")
	}
	return 0
}
