// Package dc implements dc [FILE]... (spec/full.md): a stack calculator
// on signed 64-bit integers.
package dc

import (
	"math"
	"math/bits"
	"strconv"
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

type calc struct {
	stack  []int64
	regs   [256]int64
	failed bool
}

func (c *calc) fail(msg string) {
	diag.Print(msg)
	c.failed = true
}

func (c *calc) push(v int64) { c.stack = append(c.stack, v) }

func (c *calc) put(v int64, lf bool) {
	s := strconv.FormatInt(v, 10)
	if lf {
		s += "\n"
	}
	stream.WriteString(s)
}

// binary applies a two-operand command: pop b, pop a, push a OP b.
func (c *calc) binary(op byte) {
	n := len(c.stack)
	if n < 2 {
		c.fail("stack empty")
		return
	}
	a, b := c.stack[n-2], c.stack[n-1]
	v, msg := arith(op, a, b)
	if msg != "" {
		c.fail(msg)
		return
	}
	c.stack = append(c.stack[:n-2], v)
}

func arith(op byte, a, b int64) (int64, string) {
	const overflow = "integer overflow"
	switch op {
	case '+':
		v := a + b
		if (v > a) != (b > 0) {
			return 0, overflow
		}
		return v, ""
	case '-':
		v := a - b
		if (v < a) != (b > 0) {
			return 0, overflow
		}
		return v, ""
	case '*':
		return mul(a, b)
	case '/', '%':
		if b == 0 {
			return 0, "division by zero"
		}
		if a == math.MinInt64 && b == -1 {
			if op == '%' {
				return 0, ""
			}
			return 0, overflow
		}
		if op == '/' {
			return a / b, ""
		}
		return a % b, ""
	}
	// '^'
	if b < 0 {
		return 0, "negative exponent"
	}
	if a == -1 {
		if b%2 == 0 {
			return 1, ""
		}
		return -1, ""
	}
	r := int64(1)
	for ; b > 0; b-- {
		var msg string
		if r, msg = mul(r, a); msg != "" {
			return 0, msg
		}
		if r == 0 || r == 1 && a == 1 {
			break
		}
	}
	return r, ""
}

func mul(a, b int64) (int64, string) {
	ua, ub := uint64(a), uint64(b)
	if a < 0 {
		ua = -ua
	}
	if b < 0 {
		ub = -ub
	}
	hi, lo := bits.Mul64(ua, ub)
	neg := (a < 0) != (b < 0)
	limit := uint64(math.MaxInt64)
	if neg {
		limit++
	}
	if hi != 0 || lo > limit {
		return 0, "integer overflow"
	}
	if neg {
		return int64(-lo), ""
	}
	return int64(lo), ""
}

func isqrt(a int64) int64 {
	r := int64(0)
	for bit := int64(1) << 31; bit > 0; bit >>= 1 {
		if c := r + bit; c <= a/c {
			r = c
		}
	}
	return r
}

// source is the inputs as one byte stream; each operand is read when
// the stream reaches it, and an unreadable one is reported and skipped.
type source struct {
	ops []string
	buf []byte
	pos int
	c   *calc
}

func (s *source) peek() (byte, bool) {
	for s.pos >= len(s.buf) {
		if len(s.ops) == 0 {
			return 0, false
		}
		op := s.ops[0]
		s.ops = s.ops[1:]
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			s.c.failed = true
		}
		s.buf, s.pos = data, 0
	}
	return s.buf[s.pos], true
}

func (s *source) next() (byte, bool) {
	b, ok := s.peek()
	if ok {
		s.pos++
	}
	return b, ok
}

func isDigit(b byte, ok bool) bool { return ok && b >= '0' && b <= '9' }

// run executes the program until its end or q.
func (c *calc) run(src *source) {
	for {
		ch, ok := src.next()
		if !ok {
			return
		}
		if ch >= '0' && ch <= '9' || ch == '_' {
			var digits []byte
			if ch != '_' {
				digits = append(digits, ch)
			}
			for isDigit(src.peek()) {
				b, _ := src.next()
				digits = append(digits, b)
			}
			if len(digits) == 0 {
				c.fail("unknown command: _")
				continue
			}
			v, err := strconv.ParseInt(string(digits), 10, 64)
			if err == nil && ch == '_' {
				v = -v
			} else if err != nil && ch == '_' && strings.TrimLeft(string(digits), "0") == "9223372036854775808" {
				v, err = math.MinInt64, nil
			}
			if err != nil {
				c.fail("integer overflow")
			} else {
				c.push(v)
			}
			continue
		}
		n := len(c.stack)
		switch ch {
		case ' ', '\t', '\n':
		case '+', '-', '*', '/', '%', '^':
			c.binary(ch)
		case 'v':
			if n < 1 {
				c.fail("stack empty")
			} else if c.stack[n-1] < 0 {
				c.fail("square root of negative number")
			} else {
				c.stack[n-1] = isqrt(c.stack[n-1])
			}
		case 'p', 'n', 'd':
			if n < 1 {
				c.fail("stack empty")
				break
			}
			switch ch {
			case 'p':
				c.put(c.stack[n-1], true)
			case 'n':
				c.put(c.stack[n-1], false)
				c.stack = c.stack[:n-1]
			default:
				c.push(c.stack[n-1])
			}
		case 'f':
			for k := n - 1; k >= 0; k-- {
				c.put(c.stack[k], true)
			}
		case 'c':
			c.stack = c.stack[:0]
		case 'r':
			if n < 2 {
				c.fail("stack empty")
			} else {
				c.stack[n-1], c.stack[n-2] = c.stack[n-2], c.stack[n-1]
			}
		case 'z':
			c.push(int64(n))
		case 's', 'l':
			reg, ok := src.next()
			if !ok {
				c.fail("unknown command: " + string(ch))
				return
			}
			if ch == 'l' {
				c.push(c.regs[reg])
			} else if n < 1 {
				c.fail("stack empty")
			} else {
				c.regs[reg] = c.stack[n-1]
				c.stack = c.stack[:n-1]
			}
		case 'q':
			return
		default:
			c.fail("unknown command: " + string(ch))
		}
	}
}

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) == 0 {
		ops = []string{"-"}
	}
	c := &calc{}
	c.run(&source{ops: ops, c: c})
	if c.failed {
		return 2
	}
	return 0
}
