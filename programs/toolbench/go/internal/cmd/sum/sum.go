// Package sum implements sum [-r | -s] [FILE]... (spec/full.md).
package sum

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/digest"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	var bsd, sysv bool
	p := opts.New(args, "rs")
	for p.Next() {
		if p.Letter == 'r' {
			bsd = true
		} else {
			sysv = true
		}
	}
	if p.Failed() {
		return 2
	}
	if bsd && sysv {
		return diag.ConflictingOptions()
	}
	ops := p.Operands()
	named := len(ops) > 0
	if !named {
		ops = []string{"-"}
	}
	status := 0
	buf := make([]byte, stream.BufSize)
	var line []byte
	for _, op := range ops {
		check, size, err := checksum(op, buf, sysv)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		if sysv {
			line = numconv.AppendUint(line[:0], uint64(check))
			line = numconv.AppendUint(append(line, ' '), (size+511)/512)
		} else {
			line = numconv.AppendUintPad(line[:0], uint64(check), 10, 5, '0')
			line = numconv.AppendUintPad(append(line, ' '), (size+1023)/1024, 10, 5, ' ')
		}
		if named {
			line = append(append(line, ' '), op...)
		}
		stream.Write(append(line, '\n'))
	}
	return status
}

func checksum(op string, buf []byte, sysv bool) (uint32, uint64, error) {
	f, err := stream.Open(op)
	if err != nil {
		return 0, 0, err
	}
	defer stream.Close(f)
	var bsd uint16
	var s uint32
	var size uint64
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			return 0, 0, err
		}
		if n == 0 {
			break
		}
		size += uint64(n)
		if sysv {
			s = digest.SysVSum(s, buf[:n])
		} else {
			bsd = digest.BSDSum(bsd, buf[:n])
		}
	}
	if sysv {
		return digest.SysVFinish(s), size, nil
	}
	return uint32(bsd), size, nil
}
