// Package sha512sum implements sha512sum [-c] [FILE]... (spec/full.md).
package sha512sum

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/digest"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

var newHash = digest.NewSHA512

// sumOf digests one operand.
func sumOf(op string, buf []byte) ([]byte, error) {
	f, err := stream.Open(op)
	if err != nil {
		return nil, err
	}
	defer stream.Close(f)
	h := newHash()
	for {
		n, err := stream.Read(f, buf)
		if err != nil {
			return nil, err
		}
		if n == 0 {
			return h.Sum(), nil
		}
		h.Write(buf[:n])
	}
}

func Main(args []string) int {
	check := false
	p := opts.New(args, "c")
	for p.Next() {
		check = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	buf := make([]byte, stream.BufSize)
	status := 0
	for _, op := range ops {
		if !check {
			sum, err := sumOf(op, buf)
			if err != nil {
				diag.FileError(op, err)
				status = 2
				continue
			}
			stream.WriteString(digest.SumLine(sum, op))
			continue
		}
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			status = 2
			continue
		}
		size := newHash().Size()
		var bad, unread, mismatched, good int
		for _, line := range lines.Contents(data) {
			want, name, ok := digest.ParseCheck(line, size)
			if !ok {
				bad++
				continue
			}
			good++
			pre, shown := digest.Escape(name)
			sum, err := sumOf(name, buf)
			switch {
			case err != nil:
				diag.FileError(name, err)
				stream.WriteString(pre + shown + ": FAILED open or read\n")
				unread++
			case digest.Hex(sum) == want:
				stream.WriteString(pre + shown + ": OK\n")
			default:
				stream.WriteString(pre + shown + ": FAILED\n")
				mismatched++
			}
		}
		if good == 0 {
			diag.Print(op + ": no properly formatted checksum lines found")
			status = max(status, 1)
			continue
		}
		for _, w := range digest.Warnings(bad, unread, mismatched) {
			diag.Print(w)
		}
		if unread > 0 || mismatched > 0 {
			status = max(status, 1)
		}
	}
	return status
}
