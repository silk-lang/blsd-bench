// Package patch implements patch [-p N] [-R] [-i PATCHFILE] [FILE]
// (spec/full.md): applies a unified diff.
package patch

import (
	"bytes"
	"errors"
	"strings"
	"syscall"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/fsx"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

var errBad = errors.New("bad patch")

type hunk struct {
	s1, c1 int64
	old    [][]byte
	s2, c2 int64
	new    [][]byte
}

type section struct {
	oldName, newName string
	hunks            []hunk
}

// splitLines splits data into lines that keep their LF.
func splitLines(data []byte) [][]byte {
	var out [][]byte
	for len(data) > 0 {
		i := bytes.IndexByte(data, '\n')
		if i < 0 {
			out = append(out, data)
			break
		}
		out = append(out, data[:i+1])
		data = data[i+1:]
	}
	return out
}

func chomp(b []byte) []byte {
	if len(b) > 0 && b[len(b)-1] == '\n' {
		return b[:len(b)-1]
	}
	return b
}

func patchName(rest []byte) string {
	s := chomp(rest)
	if i := bytes.IndexByte(s, '\t'); i >= 0 {
		s = s[:i]
	}
	return string(s)
}

// digits parses 1-18 digits at s[i:]; it returns the value and the index
// after them.
func digits(s []byte, i int) (int64, int, bool) {
	j := i
	for j < len(s) && s[j] >= '0' && s[j] <= '9' {
		j++
	}
	if j == i || j-i > 18 {
		return 0, i, false
	}
	v, _ := numconv.ParseCount(string(s[i:j]))
	return v, j, true
}

// parseRange parses "S[,C]" at s[i:].
func parseRange(s []byte, i int) (int64, int64, int, bool) {
	start, i, ok := digits(s, i)
	if !ok {
		return 0, 0, i, false
	}
	count := int64(1)
	if i < len(s) && s[i] == ',' {
		if count, i, ok = digits(s, i+1); !ok {
			return 0, 0, i, false
		}
	}
	return start, count, i, true
}

// parseHeader matches "@@ -S1[,C1] +S2[,C2] @@" optionally followed by a
// space and text, and an optional LF.
func parseHeader(l []byte) (h hunk, ok bool) {
	if !bytes.HasPrefix(l, []byte("@@ -")) {
		return h, false
	}
	var i int
	if h.s1, h.c1, i, ok = parseRange(l, 4); !ok {
		return h, false
	}
	if !bytes.HasPrefix(l[i:], []byte(" +")) {
		return h, false
	}
	if h.s2, h.c2, i, ok = parseRange(l, i+2); !ok {
		return h, false
	}
	if !bytes.HasPrefix(l[i:], []byte(" @@")) {
		return h, false
	}
	rest := l[i+3:]
	if len(rest) > 0 && rest[len(rest)-1] == '\n' {
		rest = rest[:len(rest)-1]
	}
	if len(rest) == 0 {
		return h, true
	}
	return h, rest[0] == ' ' && bytes.IndexByte(rest, '\n') < 0
}

func parseHunk(ls [][]byte, i int) (hunk, int, error) {
	h, ok := parseHeader(ls[i])
	if !ok {
		return h, i, errBad
	}
	needO, needN := h.c1, h.c2
	// last lists the line lists the previous line went to (nil: none).
	var last []*[][]byte
	noNewline := func() error {
		if last == nil {
			return errBad
		}
		for _, l := range last {
			t := (*l)[len(*l)-1]
			(*l)[len(*l)-1] = t[:len(t)-1]
		}
		return nil
	}
	i++
	for needO > 0 || needN > 0 {
		if i >= len(ls) {
			return h, i, errBad
		}
		l := ls[i]
		var mark byte
		if len(l) > 0 {
			mark = l[0]
		}
		var text []byte
		if len(l) > 0 {
			text = append(append([]byte(nil), chomp(l[1:])...), '\n')
		} else {
			text = []byte("\n")
		}
		switch {
		case len(l) > 0 && mark == ' ' && needO > 0 && needN > 0:
			h.old = append(h.old, text)
			h.new = append(h.new, append([]byte(nil), text...))
			needO--
			needN--
			last = []*[][]byte{&h.old, &h.new}
		case len(l) > 0 && mark == '-' && needO > 0:
			h.old = append(h.old, text)
			needO--
			last = []*[][]byte{&h.old}
		case len(l) > 0 && mark == '+' && needN > 0:
			h.new = append(h.new, text)
			needN--
			last = []*[][]byte{&h.new}
		case len(l) > 0 && mark == '\\':
			if err := noNewline(); err != nil {
				return h, i, err
			}
			last = nil
		default:
			return h, i, errBad
		}
		i++
	}
	if i < len(ls) && len(ls[i]) > 0 && ls[i][0] == '\\' {
		if err := noNewline(); err != nil {
			return h, i, err
		}
		i++
	}
	return h, i, nil
}

func parsePatch(data []byte) ([]section, error) {
	ls := splitLines(data)
	var sections []section
	for i := 0; i < len(ls); {
		if bytes.HasPrefix(ls[i], []byte("--- ")) && i+1 < len(ls) && bytes.HasPrefix(ls[i+1], []byte("+++ ")) {
			sec := section{oldName: patchName(ls[i][4:]), newName: patchName(ls[i+1][4:])}
			i += 2
			for i < len(ls) && bytes.HasPrefix(ls[i], []byte("@@")) {
				h, next, err := parseHunk(ls, i)
				if err != nil {
					return nil, err
				}
				sec.hunks = append(sec.hunks, h)
				i = next
			}
			if len(sec.hunks) == 0 {
				return nil, errBad
			}
			sections = append(sections, sec)
		} else {
			i++
		}
	}
	if len(sections) == 0 {
		return nil, errBad
	}
	return sections, nil
}

func stripComponents(name string, n int64) string {
	for ; n > 0; n-- {
		j := strings.IndexByte(name, '/')
		if j < 0 {
			return ""
		}
		name = strings.TrimLeft(name[j:], "/")
	}
	return name
}

func equalAt(text [][]byte, at int, old [][]byte) bool {
	for k, l := range old {
		if !bytes.Equal(text[at+k], l) {
			return false
		}
	}
	return true
}

func itoa(v int64) string { return string(numconv.AppendInt(nil, v)) }

func Main(args []string) int {
	reverse := false
	strip, pArg, hasP := int64(0), "", false
	patchFile := "-"
	p := opts.New(args, "Rp:i:")
	for p.Next() {
		switch p.Letter {
		case 'R':
			reverse = true
		case 'p':
			pArg, hasP = p.Arg, true
		case 'i':
			patchFile = p.Arg
		}
	}
	if p.Failed() {
		return 2
	}
	if hasP {
		v, ok := numconv.ParseCount(pArg)
		if !ok {
			return diag.InvalidNumber(pArg)
		}
		strip = v
	}
	ops := p.Operands()
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	data, err := stream.ReadFile(patchFile)
	if err != nil {
		diag.FileError(patchFile, err)
		return 2
	}
	sections, err := parsePatch(data)
	if err != nil {
		return diag.DataError(patchFile)
	}
	failed, missing := false, false
	for _, sec := range sections {
		var target string
		if len(ops) > 0 {
			target = ops[0]
		} else if sec.newName != "/dev/null" {
			target = stripComponents(sec.newName, strip)
		} else {
			target = stripComponents(sec.oldName, strip)
		}
		var text [][]byte
		content, err := stream.ReadFile(target)
		if err != nil {
			if !errors.Is(err, syscall.ENOENT) || sec.oldName != "/dev/null" {
				diag.FileError(target, err)
				missing = true
				continue
			}
		} else {
			text = splitLines(content)
		}
		stream.WriteString("patching file " + target + "\n")
		delta, lastOff := int64(0), int64(0)
		for k, h := range sec.hunks {
			s1, c1, old, new := h.s1, h.c1, h.old, h.new
			if reverse {
				s1, c1, old, new = h.s2, h.c2, h.new, h.old
			}
			stated := s1
			if c1 == 0 {
				stated = s1 + 1
			}
			base := stated + delta
			guess := base + lastOff
			hi := int64(len(text) - len(old) + 1)
			found := int64(-1)
			try := func(l int64) bool {
				if l >= 1 && l <= hi && equalAt(text, int(l-1), old) {
					found = l
					return true
				}
				return false
			}
			for d := int64(0); guess+d <= hi || guess-d >= 1; d++ {
				if d == 0 {
					if try(guess) {
						break
					}
				} else if try(guess+d) || try(guess-d) {
					break
				}
			}
			n := itoa(int64(k + 1))
			if found < 0 {
				stream.WriteString("Hunk #" + n + " FAILED at " + itoa(s1) + ".\n")
				failed = true
				continue
			}
			off := found - base
			if off != 0 {
				unit := " lines).\n"
				if off == 1 || off == -1 {
					unit = " line).\n"
				}
				stream.WriteString("Hunk #" + n + " succeeded at " + itoa(found) + " (offset " + itoa(off) + unit)
			}
			at := int(found - 1)
			rest := append([][]byte(nil), text[at+len(old):]...)
			text = append(append(text[:at], new...), rest...)
			delta += int64(len(new) - len(old))
			lastOff = off
		}
		result := bytes.Join(text, nil)
		if sec.newName == "/dev/null" && len(result) == 0 {
			if err := syscall.Unlink(target); err != nil {
				diag.FileError(target, err)
				missing = true
			}
		} else if err := fsx.PutFile(target, result); err != nil {
			diag.FileError(target, err)
			missing = true
		}
	}
	switch {
	case missing:
		return 2
	case failed:
		return 1
	}
	return 0
}
