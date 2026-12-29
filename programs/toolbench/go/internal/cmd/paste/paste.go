// Package paste implements paste [-s] [-d LIST] [FILE]... (spec/small.md).
package paste

import (
	"os"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// parseDelims expands LIST: \\ \n \t and \0 (the empty delimiter).
func parseDelims(s string) ([]string, bool) {
	if s == "" {
		return nil, false
	}
	var out []string
	for i := 0; i < len(s); i++ {
		if s[i] != '\\' {
			out = append(out, s[i:i+1])
			continue
		}
		if i++; i == len(s) {
			return nil, false
		}
		switch s[i] {
		case '\\':
			out = append(out, "\\")
		case 'n':
			out = append(out, "\n")
		case 't':
			out = append(out, "\t")
		case '0':
			out = append(out, "")
		default:
			return nil, false
		}
	}
	return out, true
}

// joiner writes parts of one output line with cyclic delimiters.
type joiner struct {
	delims []string
	gap    int
}

func (j *joiner) start() { j.gap = 0 }

func (j *joiner) part(p []byte) {
	if j.gap > 0 {
		stream.WriteString(j.delims[(j.gap-1)%len(j.delims)])
	}
	j.gap++
	stream.Write(p)
}

func Main(args []string) int {
	var serial, hasD bool
	var dArg string
	p := opts.New(args, "sd:")
	for p.Next() {
		switch p.Letter {
		case 's':
			serial = true
		case 'd':
			dArg, hasD = p.Arg, true
		}
	}
	if p.Failed() {
		return 2
	}
	j := &joiner{delims: []string{"\t"}}
	if hasD {
		d, ok := parseDelims(dArg)
		if !ok {
			return diag.InvalidArgument(dArg)
		}
		j.delims = d
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	stdin := 0
	for _, op := range ops {
		if op == "-" {
			stdin++
		}
	}
	if stdin > 1 {
		return diag.InvalidArgument("-")
	}
	files := make([]*os.File, 0, len(ops))
	failed := false
	for _, op := range ops {
		f, err := stream.Open(op)
		if err != nil {
			diag.FileError(op, err)
			failed = true
			continue
		}
		files = append(files, f)
	}
	defer func() {
		for _, f := range files {
			stream.Close(f)
		}
	}()
	if failed {
		return 2
	}
	if serial {
		// Every input is read before any output, so a read error leaves
		// stdout empty.
		contents := make([][][]byte, len(files))
		for i, f := range files {
			data, err := stream.ReadAll(f)
			if err != nil {
				diag.FileError(ops[i], err)
				return 2
			}
			contents[i] = lines.Contents(data)
		}
		for _, ls := range contents {
			j.start()
			for _, l := range ls {
				j.part(l)
			}
			stream.WriteByte('\n')
		}
		return 0
	}
	readers := make([]*lines.Reader, len(files))
	for i, f := range files {
		readers[i] = lines.New(f)
	}
	parts := make([][]byte, len(files))
	for {
		active := false
		for i, r := range readers {
			parts[i] = nil
			if r == nil {
				continue
			}
			line, ok := r.Next()
			if !ok {
				if r.Err != nil {
					diag.FileError(ops[i], r.Err)
					return 2
				}
				readers[i] = nil
				continue
			}
			parts[i] = lines.Content(line)
			active = true
		}
		if !active {
			return 0
		}
		j.start()
		for _, part := range parts {
			j.part(part)
		}
		stream.WriteByte('\n')
	}
}
