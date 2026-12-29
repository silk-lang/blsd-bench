// Package dd implements dd [OPERAND]... (spec/full.md): block copies with
// if=, of=, bs=, count=, skip=, seek= and conv=.
package dd

import (
	"math/bits"
	"os"
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
)

// mulSat multiplies, saturating at the largest int64 (an offset that
// large cannot be reached).
func mulSat(a, b int64) (int64, bool) {
	hi, lo := bits.Mul64(uint64(a), uint64(b))
	if hi != 0 || lo > 1<<63-1 {
		return 1<<63 - 1, false
	}
	return int64(lo), true
}

func read(fd int, buf []byte) (int, error) {
	for {
		n, err := syscall.Read(fd, buf)
		if err == syscall.EINTR {
			continue
		}
		return n, err
	}
}

func write(fd int, data []byte) error {
	if fd == 1 {
		_, err := os.Stdout.Write(data)
		return err
	}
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

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	bs := int64(512)
	var count, skip, seek int64 = -1, 0, 0
	iname, oname := "-", "-"
	hasIf, hasOf := false, false
	var notrunc, ucase, lcase bool
	for _, a := range p.Operands() {
		key, val, eq := strings.Cut(a, "=")
		if !eq {
			return diag.InvalidArgument(a)
		}
		switch key {
		case "if":
			iname, hasIf = val, true
		case "of":
			oname, hasOf = val, true
		case "bs":
			v, ok := numconv.ParseSize(val)
			if !ok || v == 0 {
				return diag.InvalidNumber(val)
			}
			bs = v
		case "count", "skip", "seek":
			v, ok := numconv.ParseCount(val)
			if !ok {
				return diag.InvalidNumber(val)
			}
			switch key {
			case "count":
				count = v
			case "skip":
				skip = v
			default:
				seek = v
			}
		case "conv":
			items := strings.Split(val, ",")
			var n, u, l bool
			for _, x := range items {
				switch x {
				case "notrunc":
					n = true
				case "ucase":
					u = true
				case "lcase":
					l = true
				default:
					return diag.InvalidArgument(val)
				}
			}
			if u && l {
				return diag.ConflictingOptions()
			}
			notrunc, ucase, lcase = n, u, l
		default:
			return diag.InvalidArgument(a)
		}
	}
	ifd := 0
	if hasIf {
		fd, err := syscall.Open(iname, syscall.O_RDONLY|syscall.O_CLOEXEC, 0)
		if err != nil {
			diag.FileError(iname, err)
			return 2
		}
		ifd = fd
	}
	ofd := 1
	if hasOf {
		fd, err := syscall.Open(oname, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_CLOEXEC, 0o666)
		if err != nil {
			diag.FileError(oname, err)
			return 2
		}
		ofd = fd
	}
	off, ok := mulSat(seek, bs)
	if !ok {
		diag.FileError(oname, syscall.EIO)
		return 2
	}
	if off != 0 {
		if _, err := syscall.Seek(ofd, off, 1); err != nil {
			diag.FileError(oname, err)
			return 2
		}
	}
	if hasOf && !notrunc {
		if err := syscall.Ftruncate(ofd, off); err != nil {
			diag.FileError(oname, err)
			return 2
		}
	}
	buf := make([]byte, min(bs, 64<<20))
	left, _ := mulSat(skip, bs)
	for left > 0 {
		n, err := read(ifd, buf[:min(int64(len(buf)), left)])
		if err != nil {
			diag.FileError(iname, err)
			return 2
		}
		if n == 0 {
			break
		}
		left -= int64(n)
	}
	var full, part, total int64
	for count < 0 || full+part < count {
		n, err := read(ifd, buf)
		if err != nil {
			diag.FileError(iname, err)
			return 2
		}
		if n == 0 {
			break
		}
		if int64(n) == bs {
			full++
		} else {
			part++
		}
		b := buf[:n]
		for k, c := range b {
			if ucase && c >= 'a' && c <= 'z' {
				b[k] = c - 32
			} else if lcase && c >= 'A' && c <= 'Z' {
				b[k] = c + 32
			}
		}
		if err := write(ofd, b); err != nil {
			diag.FileError(oname, err)
			return 2
		}
		total += int64(n)
	}
	rec := string(numconv.AppendInt(nil, full)) + "+" + string(numconv.AppendInt(nil, part))
	diag.Raw(rec + " records in")
	diag.Raw(rec + " records out")
	diag.Raw(string(numconv.AppendInt(nil, total)) + " bytes copied")
	return 0
}
