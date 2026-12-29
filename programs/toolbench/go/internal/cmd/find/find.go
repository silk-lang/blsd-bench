// Package find implements find [PATH]... [EXPRESSION] (spec/standard.md).
package find

import (
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/stream"
)

// test is one primary of the conjunction: kind 'n' (-name), 't' (-type)
// or 'e' (-empty).
type test struct {
	kind byte
	arg  string
}

type finder struct {
	tests              []test
	mindepth, maxdepth int64 // maxdepth < 0: unbounded
	failed             bool
}

func Main(args []string) int {
	// args[0] is the command name; PATHs run up to the first "-..." word.
	args = args[1:]
	k := 0
	for k < len(args) && !strings.HasPrefix(args[k], "-") {
		k++
	}
	paths := args[:k]
	if len(paths) == 0 {
		paths = []string{"."}
	}
	f := &finder{maxdepth: -1}
	for k < len(args) {
		a := args[k]
		switch a {
		case "-print":
			k++
			continue
		case "-empty":
			f.tests = append(f.tests, test{kind: 'e'})
			k++
			continue
		case "-name", "-type", "-maxdepth", "-mindepth":
		default:
			return diag.InvalidArgument(a)
		}
		if k+1 >= len(args) {
			return diag.Usage("missing argument: ", a)
		}
		v := args[k+1]
		switch a {
		case "-name":
			f.tests = append(f.tests, test{'n', v})
		case "-type":
			if v != "f" && v != "d" && v != "l" {
				return diag.InvalidArgument(v)
			}
			f.tests = append(f.tests, test{'t', v})
		default:
			n, ok := numconv.ParseCount(v)
			if !ok {
				return diag.InvalidNumber(v)
			}
			if a == "-maxdepth" {
				f.maxdepth = n
			} else {
				f.mindepth = n
			}
		}
		k += 2
	}
	for _, p := range paths {
		info, err := fsx.Lstat(p)
		if err != nil {
			diag.FileError(p, err)
			f.failed = true
			continue
		}
		f.visit(p, lastComponent(p), info, 0)
	}
	if f.failed {
		return 2
	}
	return 0
}

// lastComponent is the name -name matches for an operand.
func lastComponent(path string) string {
	s := strings.TrimRight(path, "/")
	if s == "" {
		if path != "" {
			return "/"
		}
		return ""
	}
	return s[strings.LastIndexByte(s, '/')+1:]
}

func (f *finder) matches(path, name string, info fsx.Info) bool {
	for _, t := range f.tests {
		switch t.kind {
		case 'n':
			if !glob(t.arg, name) {
				return false
			}
		case 't':
			if !(t.arg == "f" && info.IsReg() || t.arg == "d" && info.IsDir() || t.arg == "l" && info.IsLink()) {
				return false
			}
		case 'e':
			switch {
			case info.IsReg():
				if info.Size != 0 {
					return false
				}
			case info.IsDir():
				if names, err := fsx.ReadDir(path); err != nil || len(names) > 0 {
					return false
				}
			default:
				return false
			}
		}
	}
	return true
}

func (f *finder) visit(path, name string, info fsx.Info, depth int64) {
	if depth >= f.mindepth && f.matches(path, name, info) {
		stream.WriteString(path)
		stream.WriteByte('\n')
	}
	if !info.IsDir() || f.maxdepth >= 0 && depth >= f.maxdepth {
		return
	}
	names, err := fsx.ReadDir(path)
	if err != nil {
		diag.FileError(path, err)
		f.failed = true
		return
	}
	for _, n := range names {
		child := fsx.Child(path, n)
		ci, err := fsx.Lstat(child)
		if err != nil {
			diag.FileError(child, err)
			f.failed = true
			continue
		}
		f.visit(child, n, ci, depth+1)
	}
}

// glob matches name against a shell pattern (spec/standard.md 1).
func glob(pat, name string) bool {
	pi, ni := 0, 0
	for pi < len(pat) {
		c := pat[pi]
		if c == '*' {
			for pi < len(pat) && pat[pi] == '*' {
				pi++
			}
			if pi == len(pat) {
				return true
			}
			for k := ni; k <= len(name); k++ {
				if glob(pat[pi:], name[k:]) {
					return true
				}
			}
			return false
		}
		if ni >= len(name) {
			return false
		}
		switch c {
		case '?':
			pi++
			ni++
			continue
		case '[':
			if end, ok := setEnd(pat, pi); ok {
				if !inSet(pat[pi+1:end], name[ni]) {
					return false
				}
				pi, ni = end+1, ni+1
				continue
			}
		case '\\':
			if pi+1 < len(pat) {
				pi++
				c = pat[pi]
			}
		}
		if c != name[ni] {
			return false
		}
		pi++
		ni++
	}
	return ni == len(name)
}

// setEnd finds the ']' closing the set opened at pat[pi].
func setEnd(pat string, pi int) (int, bool) {
	end := pi + 1
	if end < len(pat) && (pat[end] == '!' || pat[end] == '^') {
		end++
	}
	if end < len(pat) && pat[end] == ']' {
		end++
	}
	for end < len(pat) && pat[end] != ']' {
		end++
	}
	return end, end < len(pat)
}

func inSet(body string, b byte) bool {
	neg := len(body) > 0 && (body[0] == '!' || body[0] == '^')
	if neg {
		body = body[1:]
	}
	hit := false
	for k := 0; k < len(body); {
		if k+2 < len(body) && body[k+1] == '-' {
			hit = hit || body[k] <= b && b <= body[k+2]
			k += 3
		} else {
			hit = hit || body[k] == b
			k++
		}
	}
	return hit != neg
}
