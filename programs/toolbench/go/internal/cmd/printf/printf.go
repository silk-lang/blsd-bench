// Package printf implements printf FORMAT [ARG]... (spec/standard.md).
// Option parsing does not apply.
package printf

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/stream"
)

var escapes = map[byte]byte{'\\': '\\', 'a': '\a', 'b': '\b', 'f': '\f', 'n': '\n',
	'r': '\r', 't': '\t', 'v': '\v', '"': '"'}

type printer struct {
	format string
	args   []string
	next   int // index of the next unused argument
	status int
}

func (p *printer) arg() (string, bool) {
	if p.next < len(p.args) {
		p.next++
		return p.args[p.next-1], true
	}
	return "", false
}

func (p *printer) intArg() int64 {
	a, _ := p.arg()
	if a == "" {
		return 0
	}
	v, ok := numconv.ParseInt(a)
	if !ok {
		diag.InvalidNumber(a)
		p.status = 2
		return 0
	}
	return v
}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

func pad(n int64) {
	stream.WriteRepeat(' ', n)
}

// pass prints the format once; false after an invalid directive.
func (p *printer) pass() bool {
	f := p.format
	for k := 0; k < len(f); {
		c := f[k]
		if c == '\\' {
			k = p.escape(k)
			continue
		}
		if c != '%' {
			stream.WriteByte(c)
			k++
			continue
		}
		start := k
		k++
		var left, zero, plus, space bool
	flags:
		for ; k < len(f); k++ {
			switch f[k] {
			case '-':
				left = true
			case '0':
				zero = true
			case '+':
				plus = true
			case ' ':
				space = true
			default:
				break flags
			}
		}
		w0 := k
		for k < len(f) && isDigit(f[k]) {
			k++
		}
		widthS := f[w0:k]
		precS, hasPrec := "", false
		if k < len(f) && f[k] == '.' {
			k++
			p0 := k
			for k < len(f) && isDigit(f[k]) {
				k++
			}
			precS, hasPrec = f[p0:k], true
			if len(precS) > 18 {
				k = len(f)
			}
		}
		if k >= len(f) || !validConv(f[k]) || len(widthS) > 18 {
			diag.InvalidArgument(f[start:min(k+1, len(f))])
			return false
		}
		conv := f[k]
		k++
		width, _ := strconv.ParseInt("0"+widthS, 10, 64)
		prec, _ := strconv.ParseInt("0"+precS, 10, 64)
		switch conv {
		case '%':
			stream.WriteByte('%')
		case 's', 'c':
			a, _ := p.arg()
			body := a
			if conv == 'c' {
				body = a[:min(1, len(a))]
			} else if hasPrec && int64(len(a)) > prec {
				body = a[:prec]
			}
			n := width - int64(len(body))
			if !left {
				pad(n)
			}
			stream.WriteString(body)
			if left {
				pad(n)
			}
		default:
			p.integer(conv, left, zero, plus, space, width, prec, hasPrec)
		}
	}
	return true
}

func validConv(c byte) bool {
	switch c {
	case 's', 'd', 'i', 'u', 'x', 'X', 'o', 'c', '%':
		return true
	}
	return false
}

// escape prints the escape at f[k] == '\\' and returns the next index.
func (p *printer) escape(k int) int {
	f := p.format
	if k+1 >= len(f) {
		stream.WriteByte('\\')
		return k + 1
	}
	d := f[k+1]
	if e, ok := escapes[d]; ok {
		stream.WriteByte(e)
		return k + 2
	}
	if d >= '0' && d <= '7' {
		e, v := k+1, 0
		for e < len(f) && e < k+4 && f[e] >= '0' && f[e] <= '7' {
			v = v*8 + int(f[e]-'0')
			e++
		}
		stream.WriteByte(byte(v))
		return e
	}
	stream.WriteByte('\\')
	return k + 1
}

func (p *printer) integer(conv byte, left, zero, plus, space bool, width, prec int64, hasPrec bool) {
	v := p.intArg()
	sign := ""
	var digits []byte
	switch conv {
	case 'd', 'i':
		u := uint64(v)
		switch {
		case v < 0:
			sign, u = "-", uint64(-v)
		case plus:
			sign = "+"
		case space:
			sign = " "
		}
		digits = strconv.AppendUint(nil, u, 10)
	case 'u':
		digits = strconv.AppendUint(nil, uint64(v), 10)
	case 'o':
		digits = strconv.AppendUint(nil, uint64(v), 8)
	default:
		digits = strconv.AppendUint(nil, uint64(v), 16)
		if conv == 'X' {
			for i, c := range digits {
				if c >= 'a' {
					digits[i] = c - 'a' + 'A'
				}
			}
		}
	}
	zeros := int64(0) // precision zeros
	if hasPrec {
		zeros = max(0, prec-int64(len(digits)))
	}
	n := width - int64(len(sign)) - zeros - int64(len(digits))
	switch {
	case left:
		stream.WriteString(sign)
		stream.WriteRepeat('0', zeros)
		stream.Write(digits)
		pad(n)
	case zero && !hasPrec:
		stream.WriteString(sign)
		stream.WriteRepeat('0', n)
		stream.Write(digits)
	default:
		pad(n)
		stream.WriteString(sign)
		stream.WriteRepeat('0', zeros)
		stream.Write(digits)
	}
}

func Main(args []string) int {
	if len(args) < 2 {
		return diag.MissingOperand()
	}
	p := &printer{format: args[1], args: args[2:]}
	for {
		before := p.next
		if !p.pass() {
			return 2
		}
		if p.next >= len(p.args) || p.next == before {
			return p.status
		}
	}
}
