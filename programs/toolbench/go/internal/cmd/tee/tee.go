// Package tee implements tee [-a] [FILE]... (spec/small.md).
package tee

import (
	"os"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func Main(args []string) int {
	mode := os.O_WRONLY | os.O_CREATE | os.O_TRUNC
	p := opts.New(args, "a")
	for p.Next() {
		mode = os.O_WRONLY | os.O_CREATE | os.O_APPEND
	}
	if p.Failed() {
		return 2
	}
	status := 0
	var files []*os.File
	for _, op := range p.Operands() {
		f, err := os.OpenFile(op, mode, 0o666)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		files = append(files, f)
	}
	defer func() {
		for _, f := range files {
			f.Close()
		}
	}()
	in, _ := stream.Open("-")
	buf := make([]byte, stream.BufSize)
	for {
		n, err := stream.Read(in, buf)
		if err != nil {
			diag.FileError("-", err)
			return 2
		}
		if n == 0 {
			return status
		}
		stream.Write(buf[:n])
		for _, f := range files {
			f.Write(buf[:n])
		}
	}
}
