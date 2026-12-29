// Package crc32 implements crc32 [FILE]... (spec/full.md).
package crc32

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/digest"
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
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	status := 0
	buf := make([]byte, stream.BufSize)
	for _, op := range ops {
		crc, err := checksum(op, buf)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		var hex [8]byte
		for k := range hex {
			hex[k] = "0123456789abcdef"[crc>>(28-4*k)&15]
		}
		stream.Write(hex[:])
		stream.WriteString("  " + op + "\n")
	}
	return status
}

func checksum(op string, buf []byte) (uint32, error) {
	f, err := stream.Open(op)
	if err != nil {
		return 0, err
	}
	defer stream.Close(f)
	var crc uint32
	for {
		n, err := stream.Read(f, buf)
		if err != nil || n == 0 {
			return crc, err
		}
		crc = digest.UpdateCRC32(crc, buf[:n])
	}
}
