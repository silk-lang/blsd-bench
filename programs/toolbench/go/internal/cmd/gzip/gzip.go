// Package gzip implements gzip [-c] [-d] [-k] [-f] [FILE]... (spec/full.md
// 8). gunzip and zcat are built from the same source.
package gzip

import (
	"strings"
	"syscall"

	"toolb/internal/lib/deflate"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/digest"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

const prog = "gzip"

func crc(p []byte) uint32 { return digest.UpdateCRC32(0, p) }

func writeAll(fd int, data []byte) error {
	for len(data) > 0 {
		n, err := syscall.Write(fd, data)
		if err == syscall.EINTR {
			continue
		}
		if err != nil {
			return err
		}
		data = data[n:]
	}
	return nil
}

// put writes result to target with the permission bits and time of info.
func put(target string, result []byte, info fsx.Info) error {
	fd, err := syscall.Open(target, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_TRUNC|syscall.O_CLOEXEC, 0o600)
	if err != nil {
		return err
	}
	err = writeAll(fd, result)
	if err == nil {
		err = syscall.Fchmod(fd, info.Mode&0o7777)
	}
	syscall.Close(fd)
	if err != nil {
		return err
	}
	return fsx.SetTimesFollow(target, info.MtimeSpec)
}

// read returns the contents of op and, for a named file, its status.
func read(op string) ([]byte, fsx.Info, error) {
	if op == "-" {
		data, err := stream.ReadFile(op)
		return data, fsx.Info{}, err
	}
	fd, err := syscall.Open(op, syscall.O_RDONLY|syscall.O_CLOEXEC, 0)
	if err != nil {
		return nil, fsx.Info{}, err
	}
	defer syscall.Close(fd)
	var st syscall.Stat_t
	if err := syscall.Fstat(fd, &st); err != nil {
		return nil, fsx.Info{}, err
	}
	info := fsx.Info{Mode: st.Mode, MtimeSpec: st.Mtim}
	data, err := stream.ReadFile(op)
	return data, info, err
}

func Main(args []string) int {
	spec := map[string]string{"gzip": "cdkf", "gunzip": "ckf", "zcat": ""}[prog]
	set := map[byte]bool{}
	p := opts.New(args, spec)
	for p.Next() {
		set[p.Letter] = true
	}
	if p.Failed() {
		return 2
	}
	decompress := prog != "gzip" || set['d']
	toStdout := prog == "zcat" || set['c']
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	failed := false
	fail := func(name string, err error) {
		diag.FileError(name, err)
		failed = true
	}
	for _, op := range ops {
		if op != "-" && decompress && !toStdout && !strings.HasSuffix(op, ".gz") {
			diag.Print(op + ": unknown suffix")
			failed = true
			continue
		}
		data, info, err := read(op)
		if err != nil {
			fail(op, err)
			continue
		}
		var result []byte
		if decompress {
			if result, err = deflate.Gunzip(data, crc); err != nil {
				diag.Print(op + ": invalid input")
				failed = true
				continue
			}
		} else {
			result = deflate.Gzip(data, crc)
		}
		if op == "-" || toStdout {
			stream.Write(result)
			continue
		}
		target := op + ".gz"
		if decompress {
			target = op[:len(op)-3]
		}
		if _, err := fsx.Lstat(target); err == nil && !set['f'] {
			diag.Print(target + ": File exists")
			failed = true
			continue
		}
		if err := put(target, result, info); err != nil {
			fail(target, err)
			continue
		}
		if !set['k'] {
			if err := syscall.Unlink(op); err != nil {
				fail(op, err)
			}
		}
	}
	if failed {
		return 2
	}
	return 0
}
