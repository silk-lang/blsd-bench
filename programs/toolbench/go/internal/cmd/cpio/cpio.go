// Package cpio implements cpio -o|-i|-t [-d] [-v] (spec/full.md 8) on SVR4
// newc archives.
package cpio

import (
	"syscall"

	"toolb/internal/lib/archive"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func create(verbose bool) int {
	list, err := stream.ReadFile("-")
	if err != nil {
		diag.FileError("-", err)
		return 2
	}
	failed := false
	var out []byte
	ino := uint32(0)
	for _, l := range lines.Contents(list) {
		name := string(l)
		info, err := fsx.Lstat(name)
		var body []byte
		if err == nil {
			switch {
			case info.IsReg():
				body, err = stream.ReadFile(name)
			case info.IsLink():
				var target string
				target, err = fsx.Readlink(name)
				body = []byte(target)
			}
		}
		if err != nil {
			diag.FileError(name, err)
			failed = true
			continue
		}
		ino++
		nlink := uint32(1)
		if info.IsDir() {
			nlink = 2
		}
		out = append(out, archive.CpioEntry([11]uint32{ino, info.Mode, 0, 0, nlink, uint32(info.Mtime),
			uint32(len(body))}, name, body)...)
		if verbose {
			diag.Raw(name)
		}
	}
	out = append(out, archive.CpioTrailer()...)
	out = append(out, archive.CpioPad(len(out))...)
	stream.Write(out)
	if failed {
		return 2
	}
	return 0
}

func Main(args []string) int {
	seen := map[byte]bool{}
	var parents, verbose bool
	p := opts.New(args, "oitdv")
	for p.Next() {
		switch p.Letter {
		case 'd':
			parents = true
		case 'v':
			verbose = true
		default:
			seen[p.Letter] = true
		}
	}
	if p.Failed() {
		return 2
	}
	var modes []byte
	for _, m := range []byte("oit") {
		if seen[m] {
			modes = append(modes, m)
		}
	}
	if len(modes) > 1 {
		return diag.ConflictingOptions()
	}
	if len(modes) == 0 {
		return diag.MissingOption()
	}
	if ops := p.Operands(); len(ops) > 0 {
		return diag.ExtraOperand(ops[0])
	}
	mode := modes[0]
	if mode == 'o' {
		return create(verbose)
	}
	data, err := stream.ReadFile("-")
	if err != nil {
		diag.FileError("-", err)
		return 2
	}
	failed := false
	var dirs []archive.DirTime
	r := archive.NewCpioReader(data)
	for {
		m, err := r.Next()
		if err != nil {
			archive.FinishDirs(dirs)
			return diag.DataError("-")
		}
		if m == nil {
			break
		}
		if mode == 't' {
			stream.WriteString(m.Name + "\n")
			if verbose {
				diag.Raw(m.Name)
			}
			continue
		}
		var kind byte
		switch m.Mode & syscall.S_IFMT {
		case syscall.S_IFREG:
			kind = archive.File
		case syscall.S_IFDIR:
			kind = archive.Dir
		case syscall.S_IFLNK:
			kind = archive.Link
		default:
			continue
		}
		if archive.Unsafe(m.Name) {
			diag.Print(m.Name + ": unsafe path")
			failed = true
			continue
		}
		mem := &archive.Member{Name: m.Name, Kind: kind, Mode: m.Mode, Mtime: m.Mtime, Data: m.Data, Link: string(m.Data)}
		if err := archive.Extract(mem, parents, &dirs); err != nil {
			diag.FileError(m.Name, err)
			failed = true
			continue
		}
		if verbose {
			diag.Raw(m.Name)
		}
	}
	archive.FinishDirs(dirs)
	if failed {
		return 2
	}
	return 0
}
