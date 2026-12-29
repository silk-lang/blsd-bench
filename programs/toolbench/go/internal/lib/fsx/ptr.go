package fsx

import (
	"syscall"
	"unsafe"
)

func ptr(p *byte) unsafe.Pointer { return unsafe.Pointer(p) }

func ptrTs(t *syscall.Timespec) unsafe.Pointer { return unsafe.Pointer(t) }
