// Package regex implements the basic regular expression subset of sed
// (spec/full.md): literals, ., [set], ^ at the start, $ at the end, * after
// an atom, \( \) groups and \1-\9 back-references. Matching is
// backtracking, leftmost and then longest-first per star, as the
// reference does.
package regex

import "errors"

// ErrSyntax reports an invalid expression.
var ErrSyntax = errors.New("invalid regular expression")

type kind uint8

const (
	kLit kind = iota
	kAny
	kSet
	kBol
	kEol
	kOpen
	kClose
	kRef
	kStar
)

type node struct {
	kind  kind
	c     byte       // kLit
	set   *[256]bool // kSet
	k     int        // group number of kOpen, kClose, kRef
	inner *node      // kStar
}

// Regex is a compiled expression.
type Regex struct {
	nodes  []node
	groups int
}

// Groups returns the number of \( \) groups.
func (r *Regex) Groups() int { return r.groups }

// special are the characters that may be escaped to stand for themselves.
const special = ".*[]\\^$/"

func isSpecial(c byte) bool {
	for i := 0; i < len(special); i++ {
		if special[i] == c {
			return true
		}
	}
	return false
}

// Compile parses rx, in which \delim stands for the delimiter itself.
func Compile(rx []byte, delim byte) (*Regex, error) {
	if len(rx) == 0 {
		return nil, ErrSyntax
	}
	r := &Regex{}
	var stack []int
	closed := map[int]bool{}
	n := len(rx)
	for i := 0; i < n; {
		c := rx[i]
		var prev *node
		if len(r.nodes) > 0 {
			prev = &r.nodes[len(r.nodes)-1]
		}
		switch {
		case c == '^' && i == 0:
			r.nodes = append(r.nodes, node{kind: kBol})
			i++
		case c == '$' && i == n-1:
			r.nodes = append(r.nodes, node{kind: kEol})
			i++
		case c == '*':
			if prev != nil && prev.kind == kClose {
				return nil, ErrSyntax
			}
			if prev != nil && (prev.kind == kLit || prev.kind == kAny || prev.kind == kSet || prev.kind == kRef) {
				inner := *prev
				*prev = node{kind: kStar, inner: &inner}
			} else {
				r.nodes = append(r.nodes, node{kind: kLit, c: c})
			}
			i++
		case c == '\\':
			if i+1 >= n {
				return nil, ErrSyntax
			}
			d := rx[i+1]
			i += 2
			switch {
			case d == delim:
				r.nodes = append(r.nodes, node{kind: kLit, c: d})
			case d == '(':
				r.groups++
				stack = append(stack, r.groups)
				r.nodes = append(r.nodes, node{kind: kOpen, k: r.groups})
			case d == ')':
				if len(stack) == 0 {
					return nil, ErrSyntax
				}
				k := stack[len(stack)-1]
				stack = stack[:len(stack)-1]
				closed[k] = true
				r.nodes = append(r.nodes, node{kind: kClose, k: k})
			case d >= '1' && d <= '9':
				if !closed[int(d-'0')] {
					return nil, ErrSyntax
				}
				r.nodes = append(r.nodes, node{kind: kRef, k: int(d - '0')})
			case isSpecial(d):
				r.nodes = append(r.nodes, node{kind: kLit, c: d})
			default:
				return nil, ErrSyntax
			}
		case c == '[':
			set, next, err := parseSet(rx, i+1, delim)
			if err != nil {
				return nil, err
			}
			r.nodes = append(r.nodes, node{kind: kSet, set: set})
			i = next
		case c == '.':
			r.nodes = append(r.nodes, node{kind: kAny})
			i++
		default:
			r.nodes = append(r.nodes, node{kind: kLit, c: c})
			i++
		}
	}
	if len(stack) > 0 {
		return nil, ErrSyntax
	}
	return r, nil
}

// parseSet parses a bracket expression whose body starts at rx[i]; it
// returns the membership table and the index after the closing ].
func parseSet(rx []byte, i int, delim byte) (*[256]bool, int, error) {
	n := len(rx)
	neg := false
	if i < n && rx[i] == '^' {
		neg = true
		i++
	}
	var members [256]bool
	first := true
	for {
		if i >= n {
			return nil, 0, ErrSyntax
		}
		b := rx[i]
		if b == ']' && !first {
			i++
			break
		}
		first = false
		if b == '\\' && i+1 < n && rx[i+1] == delim {
			b = delim
			i++
		}
		if i+2 < n && rx[i+1] == '-' && rx[i+2] != ']' {
			e := rx[i+2]
			step := 3
			if e == '\\' && i+3 < n && rx[i+3] == delim {
				e = delim
				step = 4
			}
			if e < b {
				return nil, 0, ErrSyntax
			}
			for x := int(b); x <= int(e); x++ {
				members[x] = true
			}
			i += step
		} else {
			members[b] = true
			i++
		}
	}
	var table [256]bool
	for x := range table {
		table[x] = members[x] != neg
	}
	return &table, i, nil
}

func (nd *node) one(b byte) bool {
	switch nd.kind {
	case kLit:
		return b == nd.c
	case kAny:
		return true
	}
	return nd.set[b]
}

type matcher struct {
	nodes []node
	s     []byte
	caps  []int
}

func hasPrefixAt(s, t []byte, pos int) bool {
	if pos+len(t) > len(s) {
		return false
	}
	for k := range t {
		if s[pos+k] != t[k] {
			return false
		}
	}
	return true
}

func (m *matcher) group(k int) []byte {
	lo, hi := m.caps[2*k], m.caps[2*k+1]
	if lo < 0 {
		lo = 0
	}
	if hi < 0 {
		hi = len(m.s)
	}
	if lo > hi {
		return nil
	}
	return m.s[lo:hi]
}

// match returns the end of a match of nodes[i:] at pos, or -1.
func (m *matcher) match(i, pos int) int {
	if i == len(m.nodes) {
		return pos
	}
	nd := &m.nodes[i]
	s := m.s
	switch nd.kind {
	case kLit, kAny, kSet:
		if pos < len(s) && nd.one(s[pos]) {
			return m.match(i+1, pos+1)
		}
		return -1
	case kBol:
		if pos == 0 {
			return m.match(i+1, pos)
		}
		return -1
	case kEol:
		if pos == len(s) {
			return m.match(i+1, pos)
		}
		return -1
	case kOpen, kClose:
		slot := 2 * nd.k
		if nd.kind == kClose {
			slot++
		}
		old := m.caps[slot]
		m.caps[slot] = pos
		r := m.match(i+1, pos)
		if r < 0 {
			m.caps[slot] = old
		}
		return r
	case kRef:
		t := m.group(nd.k)
		if hasPrefixAt(s, t, pos) {
			return m.match(i+1, pos+len(t))
		}
		return -1
	}
	inner := nd.inner
	if inner.kind == kRef {
		t := m.group(inner.k)
		if len(t) == 0 {
			return m.match(i+1, pos)
		}
		ends := []int{pos}
		for hasPrefixAt(s, t, ends[len(ends)-1]) {
			ends = append(ends, ends[len(ends)-1]+len(t))
		}
		for k := len(ends) - 1; k >= 0; k-- {
			if r := m.match(i+1, ends[k]); r >= 0 {
				return r
			}
		}
		return -1
	}
	e := pos
	for e < len(s) && inner.one(s[e]) {
		e++
	}
	for ; e >= pos; e-- {
		if r := m.match(i+1, e); r >= 0 {
			return r
		}
	}
	return -1
}

// MatchAt matches at exactly start; it returns the capture offsets (pairs
// for the whole match and each group, -1 when unset) or nil.
func (r *Regex) MatchAt(s []byte, start int) []int {
	m := &matcher{nodes: r.nodes, s: s, caps: make([]int, 2*(r.groups+1))}
	for k := range m.caps {
		m.caps[k] = -1
	}
	end := m.match(0, start)
	if end < 0 {
		return nil
	}
	m.caps[0], m.caps[1] = start, end
	return m.caps
}

// Search returns the captures of the first match starting at or after
// pos, or nil.
func (r *Regex) Search(s []byte, pos int) []int {
	for st := pos; st <= len(s); st++ {
		if caps := r.MatchAt(s, st); caps != nil {
			return caps
		}
	}
	return nil
}
