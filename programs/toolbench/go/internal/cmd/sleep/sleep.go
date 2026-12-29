// Package sleep implements sleep SECONDS (spec/standard.md).
package sleep

import (
	"strings"
	"time"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func digits(s string, lo, hi int) bool {
	if len(s) < lo || len(s) > hi {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 1 {
		return diag.ExtraOperand(ops[1])
	}
	whole, frac, dot := strings.Cut(ops[0], ".")
	if !digits(whole, 1, 18) || dot && !digits(frac, 1, 9) {
		return diag.InvalidNumber(ops[0])
	}
	stream.Flush()
	var secs int64
	for i := 0; i < len(whole); i++ {
		secs = secs*10 + int64(whole[i]-'0')
	}
	var nanos int64
	for i := 0; i < 9; i++ {
		nanos *= 10
		if i < len(frac) {
			nanos += int64(frac[i] - '0')
		}
	}
	// Sleep in chunks so that huge values do not overflow a Duration.
	const chunk = int64(1) << 30
	for secs > chunk {
		time.Sleep(time.Duration(chunk) * time.Second)
		secs -= chunk
	}
	time.Sleep(time.Duration(secs)*time.Second + time.Duration(nanos))
	return 0
}
