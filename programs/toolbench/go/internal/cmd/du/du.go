// Package du implements du [-a] [-s] [PATH]... (spec/standard.md).
package du

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type walker struct {
	all, summary, failed bool
	line                 []byte
}

func (w *walker) put(size int64, path string) {
	w.line = numconv.AppendInt(w.line[:0], size)
	w.line = append(append(append(w.line, '\t'), path...), '\n')
	stream.Write(w.line)
}

// walk returns the apparent size of path, printing as it goes.
func (w *walker) walk(path string, info fsx.Info, top bool) int64 {
	if !info.IsDir() {
		var size int64
		if info.IsReg() || info.IsLink() {
			size = info.Size
		}
		if top || w.all {
			w.put(size, path)
		}
		return size
	}
	var total int64
	names, err := fsx.ReadDir(path)
	if err != nil {
		diag.FileError(path, err)
		w.failed = true
	}
	for _, n := range names {
		child := fsx.Child(path, n)
		ci, err := fsx.Lstat(child)
		if err != nil {
			diag.FileError(child, err)
			w.failed = true
			continue
		}
		total += w.walk(child, ci, false)
	}
	if top || !w.summary {
		w.put(total, path)
	}
	return total
}

func Main(args []string) int {
	var w walker
	p := opts.New(args, "as")
	for p.Next() {
		if p.Letter == 'a' {
			w.all = true
		} else {
			w.summary = true
		}
	}
	if p.Failed() {
		return 2
	}
	if w.all && w.summary {
		return diag.ConflictingOptions()
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"."}
	}
	for _, op := range ops {
		info, err := fsx.Lstat(op)
		if err != nil {
			diag.FileError(op, err)
			w.failed = true
			continue
		}
		w.walk(op, info, true)
	}
	if w.failed {
		return 2
	}
	return 0
}
