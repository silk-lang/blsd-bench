// Package tree implements tree [-a] [-d] [PATH] (spec/standard.md).
package tree

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

const (
	branch     = "├── "
	lastBranch = "└── "
	pipe       = "│   "
	space      = "    "
)

type tree struct {
	all, dirsOnly bool
	dirs, files   int64
}

func plural(n int64, one, many string) string {
	if n == 1 {
		return strconv.FormatInt(n, 10) + one
	}
	return strconv.FormatInt(n, 10) + many
}

func (t *tree) summary() {
	text := plural(t.dirs, " directory", " directories")
	if !t.dirsOnly {
		text += ", " + plural(t.files, " file", " files")
	}
	stream.WriteString("\n" + text + "\n")
}

func (t *tree) walk(path, prefix string) {
	names, _ := fsx.ReadDir(path) // an unreadable directory shows as empty
	type shown struct {
		name, path string
		info       fsx.Info
	}
	var entries []shown
	for _, n := range names {
		if n[0] == '.' && !t.all {
			continue
		}
		child := fsx.Child(path, n)
		info, err := fsx.Lstat(child)
		if err != nil || t.dirsOnly && !info.IsDir() {
			continue
		}
		entries = append(entries, shown{n, child, info})
	}
	for k, e := range entries {
		last := k == len(entries)-1
		mark, below := branch, pipe
		if last {
			mark, below = lastBranch, space
		}
		stream.WriteString(prefix + mark + e.name)
		if e.info.IsLink() {
			if target, err := fsx.Readlink(e.path); err == nil {
				stream.WriteString(" -> " + target)
			}
		}
		stream.WriteByte('\n')
		if e.info.IsDir() {
			t.dirs++
			t.walk(e.path, prefix+below)
		} else {
			t.files++
		}
	}
}

func Main(args []string) int {
	var t tree
	p := opts.New(args, "ad")
	for p.Next() {
		if p.Letter == 'a' {
			t.all = true
		} else {
			t.dirsOnly = true
		}
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	root := "."
	if len(ops) == 1 {
		root = ops[0]
	}
	if info, err := fsx.Lstat(root); err != nil || !info.IsDir() {
		stream.WriteString(root + "  [error opening dir]\n")
		t.summary()
		return 2
	}
	stream.WriteString(root + "\n")
	t.walk(root, "")
	t.summary()
	return 0
}
