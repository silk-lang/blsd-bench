// Package ls implements ls [-a] [-l] [-d] [PATH]... (spec/standard.md).
package ls

import (
	"slices"
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type lister struct {
	all, long, failed bool
}

// entry writes one listing line for path, shown as name.
func (l *lister) entry(path, name string, info fsx.Info) {
	if l.long {
		stream.WriteString(info.ModeString())
		stream.WriteByte(' ')
		if info.IsDir() {
			stream.WriteByte('-')
		} else {
			stream.WriteString(strconv.FormatInt(info.Size, 10))
		}
		stream.WriteByte(' ')
	}
	stream.WriteString(name)
	if l.long && info.IsLink() {
		if target, err := fsx.Readlink(path); err == nil {
			stream.WriteString(" -> " + target)
		}
	}
	stream.WriteByte('\n')
}

func (l *lister) lstat(path string) (fsx.Info, bool) {
	info, err := fsx.Lstat(path)
	if err != nil {
		diag.FileError(path, err)
		l.failed = true
		return info, false
	}
	return info, true
}

func Main(args []string) int {
	var l lister
	asFiles := false
	p := opts.New(args, "ald")
	for p.Next() {
		switch p.Letter {
		case 'a':
			l.all = true
		case 'l':
			l.long = true
		case 'd':
			asFiles = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"."}
	}
	type file struct {
		path string
		info fsx.Info
	}
	var files []file
	var dirs []string
	for _, op := range ops {
		info, ok := l.lstat(op)
		if !ok {
			continue
		}
		if info.IsDir() && !asFiles {
			dirs = append(dirs, op)
		} else {
			files = append(files, file{op, info})
		}
	}
	slices.SortStableFunc(files, func(a, b file) int {
		switch {
		case a.path < b.path:
			return -1
		case a.path > b.path:
			return 1
		}
		return 0
	})
	slices.Sort(dirs)
	printed := false
	for _, f := range files {
		l.entry(f.path, f.path, f.info)
		printed = true
	}
	for _, d := range dirs {
		if printed {
			stream.WriteByte('\n')
		}
		printed = true
		if len(ops) > 1 {
			stream.WriteString(d + ":\n")
		}
		names, err := fsx.ReadDir(d)
		if err != nil {
			diag.FileError(d, err)
			l.failed = true
			continue
		}
		for _, name := range names {
			if name[0] == '.' && !l.all {
				continue
			}
			path := fsx.Child(d, name)
			if info, ok := l.lstat(path); ok {
				l.entry(path, name, info)
			}
		}
	}
	if l.failed {
		return 2
	}
	return 0
}
