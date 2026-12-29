// Package cksum implements cksum [FILE]... (spec/small.md).
package cksum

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
	named := len(ops) > 0
	if !named {
		ops = []string{"-"}
	}
	status := 0
	buf := make([]byte, stream.BufSize)
	for _, op := range ops {
		var sum digest.Cksum
		err := checksum(op, buf, &sum)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		stream.WriteUint(uint64(sum.Sum()))
		stream.WriteByte(' ')
		stream.WriteUint(sum.Size())
		if named {
			stream.WriteByte(' ')
			stream.WriteString(op)
		}
		stream.WriteByte('\n')
	}
	return status
}

func checksum(op string, buf []byte, sum *digest.Cksum) error {
	f, err := stream.Open(op)
	if err != nil {
		return err
	}
	defer stream.Close(f)
	for {
		n, err := stream.Read(f, buf)
		if err != nil || n == 0 {
			return err
		}
		sum.Write(buf[:n])
	}
}
