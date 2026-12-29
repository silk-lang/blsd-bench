// Package expr implements expr EXPRESSION (spec/standard.md). Option
// parsing does not apply; values are byte strings, integers are parsed
// where an operator needs them.
package expr

import (
	"math"
	"math/bits"
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/stream"
)

// exprError is a diagnostic that ends evaluation with status 2.
type exprError string

// node is a parsed expression: a leaf value (op == "") or an operator.
type node struct {
	op          string
	value       string
	left, right *node
}

var levels = [][]string{{"|"}, {"&"}, {"=", "!=", "<", "<=", ">", ">="}, {"+", "-"}, {"*", "/", "%"}}

type parser struct {
	toks []string
	pos  int
}

func (p *parser) peek() (string, bool) {
	if p.pos < len(p.toks) {
		return p.toks[p.pos], true
	}
	return "", false
}

func (p *parser) parse(level int) *node {
	if level == len(levels) {
		t, ok := p.peek()
		p.pos++
		if !ok || t == ")" {
			panic(exprError("syntax error"))
		}
		if t == "(" {
			n := p.parse(0)
			if t, ok := p.peek(); !ok || t != ")" {
				panic(exprError("syntax error"))
			}
			p.pos++
			return n
		}
		return &node{value: t}
	}
	n := p.parse(level + 1)
	for {
		t, ok := p.peek()
		if !ok || !contains(levels[level], t) {
			return n
		}
		p.pos++
		n = &node{op: t, left: n, right: p.parse(level + 1)}
	}
}

func contains(list []string, s string) bool {
	for _, x := range list {
		if x == s {
			return true
		}
	}
	return false
}

// null reports whether v is empty or an integer equal to 0.
func null(v string) bool {
	n, ok := numconv.ParseInt(v)
	return v == "" || ok && n == 0
}

func number(v string) int64 {
	n, ok := numconv.ParseInt(v)
	if !ok {
		panic(exprError("non-integer argument"))
	}
	return n
}

func boolValue(b bool) string {
	if b {
		return "1"
	}
	return "0"
}

func compare(a, b string) int {
	x, okA := numconv.ParseInt(a)
	y, okB := numconv.ParseInt(b)
	switch {
	case !okA || !okB:
		switch {
		case a < b:
			return -1
		case a > b:
			return 1
		}
		return 0
	case x < y:
		return -1
	case x > y:
		return 1
	}
	return 0
}

func arith(op string, x, y int64) int64 {
	overflow := func() { panic(exprError("integer overflow")) }
	switch op {
	case "+":
		v := x + y
		if (v > x) != (y > 0) {
			overflow()
		}
		return v
	case "-":
		v := x - y
		if (v < x) != (y > 0) {
			overflow()
		}
		return v
	case "*":
		hi, lo := bits.Mul64(uint64(abs(x)), uint64(abs(y)))
		neg := (x < 0) != (y < 0)
		limit := uint64(math.MaxInt64)
		if neg {
			limit++
		}
		if hi != 0 || lo > limit {
			overflow()
		}
		if neg {
			return int64(-lo)
		}
		return int64(lo)
	}
	if y == 0 {
		panic(exprError("division by zero"))
	}
	if op == "/" {
		if x == math.MinInt64 && y == -1 {
			overflow()
		}
		return x / y
	}
	if y == -1 {
		return 0
	}
	return x % y
}

// abs returns |v| as an unsigned-safe int64 bit pattern (MinInt64 stays
// MinInt64, whose uint64 value is 2^63).
func abs(v int64) int64 {
	if v < 0 {
		return -v
	}
	return v
}

func eval(n *node) string {
	if n.op == "" {
		return n.value
	}
	a, b := eval(n.left), eval(n.right)
	switch n.op {
	case "|":
		switch {
		case !null(a):
			return a
		case !null(b):
			return b
		}
		return "0"
	case "&":
		if !null(a) && !null(b) {
			return a
		}
		return "0"
	case "=":
		return boolValue(compare(a, b) == 0)
	case "!=":
		return boolValue(compare(a, b) != 0)
	case "<":
		return boolValue(compare(a, b) < 0)
	case "<=":
		return boolValue(compare(a, b) <= 0)
	case ">":
		return boolValue(compare(a, b) > 0)
	case ">=":
		return boolValue(compare(a, b) >= 0)
	}
	x, y := number(a), number(b)
	return strconv.FormatInt(arith(n.op, x, y), 10)
}

func Main(args []string) (status int) {
	defer func() {
		if r := recover(); r != nil {
			msg, ok := r.(exprError)
			if !ok {
				panic(r)
			}
			diag.Print(string(msg))
			status = 2
		}
	}()
	p := &parser{toks: args[1:]}
	tree := p.parse(0)
	if p.pos != len(p.toks) {
		panic(exprError("syntax error"))
	}
	res := eval(tree)
	stream.WriteString(res + "\n")
	if null(res) {
		return 1
	}
	return 0
}
