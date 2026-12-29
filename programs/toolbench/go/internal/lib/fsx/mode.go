package fsx

import "strings"

// Mode is a parsed mode operand (spec/full.md 1): octal or symbolic.
type Mode struct {
	octal   bool
	value   uint32 // octal value
	clauses []clause
}

type clause struct {
	who  uint32 // bits of u, g, o: 0700, 0070, 0007
	op   byte   // '+', '-', '='
	perm string // letters from "rwxX"
}

// ParseMode parses 1-4 octal digits or comma-separated WHO*OP PERM*
// clauses; false means invalid.
func ParseMode(s string) (Mode, bool) {
	if s == "" {
		return Mode{}, false
	}
	if s[0] >= '0' && s[0] <= '7' {
		if len(s) > 4 {
			return Mode{}, false
		}
		var v uint32
		for i := 0; i < len(s); i++ {
			if s[i] < '0' || s[i] > '7' {
				return Mode{}, false
			}
			v = v*8 + uint32(s[i]-'0')
		}
		return Mode{octal: true, value: v}, true
	}
	var m Mode
	for _, part := range strings.Split(s, ",") {
		var c clause
		i := 0
		for ; i < len(part) && strings.IndexByte("ugoa", part[i]) >= 0; i++ {
			switch part[i] {
			case 'u':
				c.who |= 0o700
			case 'g':
				c.who |= 0o070
			case 'o':
				c.who |= 0o007
			default:
				c.who |= 0o777
			}
		}
		if c.who == 0 {
			c.who = 0o777
		}
		if i == len(part) || strings.IndexByte("+-=", part[i]) < 0 {
			return Mode{}, false
		}
		c.op = part[i]
		c.perm = part[i+1:]
		for k := 0; k < len(c.perm); k++ {
			if strings.IndexByte("rwxX", c.perm[k]) < 0 {
				return Mode{}, false
			}
		}
		m.clauses = append(m.clauses, c)
	}
	return m, true
}

// Apply returns the permission and special bits that the mode gives a
// file whose current bits are cur (isDir for X).
func (m Mode) Apply(cur uint32, isDir bool) uint32 {
	if m.octal {
		return m.value
	}
	cur &= 0o7777
	for _, c := range m.clauses {
		var bits uint32
		for k := 0; k < len(c.perm); k++ {
			switch c.perm[k] {
			case 'r':
				bits |= 0o444
			case 'w':
				bits |= 0o222
			case 'x':
				bits |= 0o111
			case 'X':
				if isDir || cur&0o111 != 0 {
					bits |= 0o111
				}
			}
		}
		bits &= c.who
		switch c.op {
		case '+':
			cur |= bits
		case '-':
			cur &^= bits
		default:
			cur = cur&^c.who | bits
		}
	}
	return cur
}
