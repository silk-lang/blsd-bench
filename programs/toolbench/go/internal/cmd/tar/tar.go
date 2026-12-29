// Package tar implements tar -c|-t|-x [-v] [-f ARCHIVE] [-C DIR] [PATH]...
// (spec/full.md 8) on POSIX ustar archives.
package tar

import (
	"strings"
	"syscall"

	"toolb/internal/lib/archive"
	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type state struct {
	verbose bool
	failed  bool
	out     []byte
}

func (s *state) fileError(path string, err error) {
	diag.FileError(path, err)
	s.failed = true
}

// enter changes to dir when -C was given; false after reporting.
func enter(dir string, has bool) bool {
	if !has {
		return true
	}
	if err := syscall.Chdir(dir); err != nil {
		diag.FileError(dir, err)
		return false
	}
	return true
}

// add archives path and, for a directory, everything below it.
func (s *state) add(path string) {
	info, err := fsx.Lstat(path)
	if err != nil {
		s.fileError(path, err)
		return
	}
	var body []byte
	var link string
	var typ byte
	name := path
	switch {
	case info.IsDir():
		typ = archive.TarDir
		if !strings.HasSuffix(path, "/") {
			name = path + "/"
		}
	case info.IsLink():
		typ = archive.TarSymlink
		link, _ = fsx.Readlink(path)
	case info.IsReg():
		typ = archive.TarFile
		if body, err = stream.ReadFile(path); err != nil {
			s.fileError(path, err)
			return
		}
	default:
		s.fileError(path, syscall.EIO)
		return
	}
	hdr, ok := archive.TarHeader(name, info.Mode&0o7777, int64(len(body)), info.Mtime, typ, link)
	if !ok {
		diag.Print(path + ": name too long")
		s.failed = true
	} else {
		s.out = append(s.out, hdr...)
		s.out = append(s.out, body...)
		s.out = append(s.out, archive.TarPad(len(body))...)
		if s.verbose {
			diag.Raw(name)
		}
	}
	if typ == archive.TarDir {
		names, err := fsx.ReadDir(path)
		if err != nil {
			s.fileError(path, err)
			return
		}
		for _, n := range names {
			s.add(fsx.Child(path, n))
		}
	}
}

func create(s *state, name string, cdir string, hasC bool, paths []string) int {
	fd := -1
	if name != "-" {
		var err error
		fd, err = syscall.Open(name, syscall.O_WRONLY|syscall.O_CREAT|syscall.O_TRUNC|syscall.O_CLOEXEC, 0o666)
		if err != nil {
			diag.FileError(name, err)
			return 2
		}
		defer syscall.Close(fd)
	}
	if !enter(cdir, hasC) {
		return 2
	}
	for _, p := range paths {
		s.add(p)
	}
	s.out = append(s.out, archive.TarEnd(len(s.out))...)
	if fd < 0 {
		stream.Write(s.out)
	} else {
		data := s.out
		for len(data) > 0 {
			n, err := syscall.Write(fd, data)
			if err == syscall.EINTR {
				continue
			}
			if err != nil {
				diag.FileError(name, err)
				return 2
			}
			data = data[n:]
		}
	}
	if s.failed {
		return 2
	}
	return 0
}

func Main(args []string) int {
	var modes []byte
	seen := map[byte]bool{}
	s := &state{}
	name, cdir, hasC := "-", "", false
	p := opts.New(args, "ctxvf:C:")
	for p.Next() {
		switch p.Letter {
		case 'c', 't', 'x':
			seen[p.Letter] = true
		case 'v':
			s.verbose = true
		case 'f':
			name = p.Arg
		case 'C':
			cdir, hasC = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	for _, m := range []byte("ctx") {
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
	mode := modes[0]
	ops := p.Operands()
	if mode == 'c' {
		if len(ops) < 1 {
			return diag.MissingOperand()
		}
		return create(s, name, cdir, hasC, ops)
	}
	data, err := stream.ReadFile(name)
	if err != nil {
		diag.FileError(name, err)
		return 2
	}
	if !enter(cdir, hasC) {
		return 2
	}
	paths := make([]string, len(ops))
	for k, op := range ops {
		paths[k] = archive.TrimSlash(op)
	}
	matched := make([]bool, len(ops))
	selected := func(n string) bool {
		if len(ops) == 0 {
			return true
		}
		n = archive.TrimSlash(n)
		hit := false
		for k, p := range paths {
			if n == p || strings.HasPrefix(n, p+"/") {
				matched[k] = true
				hit = true
			}
		}
		return hit
	}
	var dirs []archive.DirTime
	r := archive.NewTarReader(data)
	for {
		m, err := r.Next()
		if err != nil {
			archive.FinishDirs(dirs)
			return diag.DataError(name)
		}
		if m == nil {
			break
		}
		kind := archive.TarKind(m.Type)
		if kind == 0 || !selected(m.Name) {
			continue
		}
		if mode == 't' {
			if !s.verbose {
				stream.WriteString(m.Name + "\n")
				continue
			}
			bits := uint32(syscall.S_IFREG)
			switch kind {
			case archive.Dir:
				bits = syscall.S_IFDIR
			case archive.Link:
				bits = syscall.S_IFLNK
			}
			line := fsx.Info{Mode: bits | m.Mode&0o777}.ModeString() + " "
			line = string(numconv.AppendInt([]byte(line), m.Size)) + " " + m.Name
			if kind == archive.Link {
				line += " -> " + m.Link
			}
			stream.WriteString(line + "\n")
			continue
		}
		if archive.Unsafe(m.Name) {
			diag.Print(m.Name + ": unsafe path")
			s.failed = true
			continue
		}
		mem := &archive.Member{Name: m.Name, Kind: kind, Mode: m.Mode, Mtime: m.Mtime, Data: m.Data, Link: m.Link}
		if err := archive.Extract(mem, true, &dirs); err != nil {
			s.fileError(m.Name, err)
			continue
		}
		if s.verbose {
			diag.Raw(m.Name)
		}
	}
	archive.FinishDirs(dirs)
	for k, op := range ops {
		if !matched[k] {
			diag.Print(op + ": not found")
			s.failed = true
		}
	}
	if s.failed {
		return 2
	}
	return 0
}
