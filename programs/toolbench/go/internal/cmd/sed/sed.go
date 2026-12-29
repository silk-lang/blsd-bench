// Package sed implements sed [-n] SCRIPT [FILE] (spec/full.md): the
// commands p d q = and s with line, $ and /RE/ addresses and ranges.
package sed

import (
	"errors"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/regex"
	"toolb/internal/lib/stream"
)

var errScript = errors.New("invalid script")

type addrKind uint8

const (
	aNone addrKind = iota
	aNum
	aLast
	aRe
)

type address struct {
	kind addrKind
	num  int64
	re   *regex.Regex
}

// part of a replacement: literal text, or group k (0 for &) when ref.
type part struct {
	lit []byte
	ref bool
	k   int
}

type command struct {
	a1, a2 address
	neg    bool
	active bool
	cmd    byte
	// s
	re   *regex.Regex
	repl []part
	g, p bool
	nth  int64
}

type parser struct {
	s []byte
	i int
}

func (ps *parser) blanks() {
	for ps.i < len(ps.s) && (ps.s[ps.i] == ' ' || ps.s[ps.i] == '\t') {
		ps.i++
	}
}

func isDigit(c byte) bool { return c >= '0' && c <= '9' }

// digits parses a run of 1-18 digits at the cursor.
func (ps *parser) digits() (int64, error) {
	j := ps.i
	for j < len(ps.s) && isDigit(ps.s[j]) {
		j++
	}
	if j-ps.i > 18 {
		return 0, errScript
	}
	v, _ := numconv.ParseCount(string(ps.s[ps.i:j]))
	ps.i = j
	return v, nil
}

// delimited returns the text up to the unescaped delimiter d and skips it.
func (ps *parser) delimited(d byte) ([]byte, error) {
	s := ps.s
	start := ps.i
	j := ps.i
	for {
		if j >= len(s) || s[j] == '\n' {
			return nil, errScript
		}
		if s[j] == '\\' {
			if j+1 >= len(s) || s[j+1] == '\n' {
				return nil, errScript
			}
			j += 2
			continue
		}
		if s[j] == d {
			ps.i = j + 1
			return s[start:j], nil
		}
		j++
	}
}

func (ps *parser) address() (address, error) {
	s := ps.s
	if ps.i < len(s) && isDigit(s[ps.i]) {
		v, err := ps.digits()
		return address{kind: aNum, num: v}, err
	}
	if ps.i < len(s) && s[ps.i] == '$' {
		ps.i++
		return address{kind: aLast}, nil
	}
	if ps.i < len(s) && s[ps.i] == '/' {
		ps.i++
		body, err := ps.delimited('/')
		if err != nil {
			return address{}, err
		}
		re, err := regex.Compile(body, '/')
		if err != nil {
			return address{}, errScript
		}
		return address{kind: aRe, re: re}, nil
	}
	return address{}, nil
}

func parseRepl(r []byte, d byte, groups int) ([]part, error) {
	var parts []part
	var lit []byte
	flush := func() {
		parts = append(parts, part{lit: lit})
		lit = nil
	}
	for i := 0; i < len(r); {
		c := r[i]
		if c == '\\' {
			e := r[i+1]
			i += 2
			switch {
			case e == d:
				lit = append(lit, e)
			case e == 'n':
				lit = append(lit, '\n')
			case e == '&' || e == '\\':
				lit = append(lit, e)
			case e >= '1' && e <= '9':
				if int(e-'0') > groups {
					return nil, errScript
				}
				flush()
				parts = append(parts, part{ref: true, k: int(e - '0')})
			default:
				return nil, errScript
			}
			continue
		}
		if c == '&' {
			flush()
			parts = append(parts, part{ref: true})
		} else {
			lit = append(lit, c)
		}
		i++
	}
	flush()
	return parts, nil
}

func parse(script []byte) ([]*command, error) {
	ps := &parser{s: script}
	s := script
	n := len(s)
	var cmds []*command
	for {
		ps.blanks()
		if ps.i >= n {
			break
		}
		if s[ps.i] == ';' || s[ps.i] == '\n' {
			ps.i++
			continue
		}
		c := &command{}
		var err error
		if c.a1, err = ps.address(); err != nil {
			return nil, err
		}
		if c.a1.kind != aNone && ps.i < n && s[ps.i] == ',' {
			ps.i++
			if c.a2, err = ps.address(); err != nil {
				return nil, err
			}
			if c.a2.kind == aNone {
				return nil, errScript
			}
		}
		ps.blanks()
		if ps.i < n && s[ps.i] == '!' {
			c.neg = true
			ps.i++
			ps.blanks()
		}
		if ps.i >= n {
			return nil, errScript
		}
		k := s[ps.i]
		ps.i++
		switch k {
		case 'p', 'd', 'q', '=':
			c.cmd = k
		case 's':
			if ps.i >= n || s[ps.i] == '\\' || s[ps.i] == '\n' {
				return nil, errScript
			}
			d := s[ps.i]
			ps.i++
			body, err := ps.delimited(d)
			if err != nil {
				return nil, err
			}
			rbody, err := ps.delimited(d)
			if err != nil {
				return nil, err
			}
			if c.re, err = regex.Compile(body, d); err != nil {
				return nil, errScript
			}
			if c.repl, err = parseRepl(rbody, d, c.re.Groups()); err != nil {
				return nil, err
			}
			for ps.i < n && s[ps.i] != ' ' && s[ps.i] != '\t' && s[ps.i] != ';' && s[ps.i] != '\n' {
				f := s[ps.i]
				switch {
				case f == 'g' && !c.g:
					c.g = true
					ps.i++
				case f == 'p' && !c.p:
					c.p = true
					ps.i++
				case isDigit(f) && c.nth == 0:
					v, err := ps.digits()
					if err != nil || v == 0 {
						return nil, errScript
					}
					c.nth = v
				default:
					return nil, errScript
				}
			}
			if c.nth == 0 {
				c.nth = 1
			}
			c.cmd = 's'
		default:
			return nil, errScript
		}
		ps.blanks()
		if ps.i < n && s[ps.i] != ';' && s[ps.i] != '\n' {
			return nil, errScript
		}
		cmds = append(cmds, c)
	}
	return cmds, nil
}

// substitute applies an s command to the pattern space.
func substitute(ps []byte, c *command) ([]byte, bool) {
	var out []byte
	copied, pos := 0, 0
	count := int64(0)
	did := false
	for pos <= len(ps) {
		caps := c.re.Search(ps, pos)
		if caps == nil {
			break
		}
		s0, e0 := caps[0], caps[1]
		count++
		if count == c.nth || c.g && count > c.nth {
			out = append(out, ps[copied:s0]...)
			for _, p := range c.repl {
				if !p.ref {
					out = append(out, p.lit...)
					continue
				}
				lo, hi := caps[2*p.k], caps[2*p.k+1]
				if lo < 0 {
					lo = 0
				}
				if hi < 0 {
					hi = len(ps)
				}
				if lo < hi {
					out = append(out, ps[lo:hi]...)
				}
			}
			copied = e0
			did = true
			if !c.g {
				break
			}
		}
		if e0 == s0 {
			pos = e0 + 1
		} else {
			pos = e0
		}
	}
	if !did {
		return ps, false
	}
	return append(out, ps[copied:]...), true
}

func Main(args []string) int {
	quiet := false
	p := opts.New(args, "n")
	for p.Next() {
		quiet = true
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 1 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	cmds, err := parse([]byte(ops[0]))
	if err != nil {
		return diag.Usage("invalid script", "")
	}
	in := "-"
	if len(ops) > 1 {
		in = ops[1]
	}
	data, err := stream.ReadFile(in)
	if err != nil {
		diag.FileError(in, err)
		return 2
	}
	var lines [][]byte
	for i := 0; i < len(data); {
		j := i
		for j < len(data) && data[j] != '\n' {
			j++
		}
		if j < len(data) {
			j++
		}
		lines = append(lines, data[i:j])
		i = j
	}
	owed := false
	emit := func(b []byte) {
		if owed {
			stream.WriteByte('\n')
			owed = false
		}
		stream.Write(b)
	}
	for idx, line := range lines {
		lineno := int64(idx + 1)
		last := idx == len(lines)-1
		hasNL := line[len(line)-1] == '\n'
		ps := line
		if hasNL {
			ps = line[:len(line)-1]
		}
		emitPS := func() {
			emit(ps)
			if hasNL {
				stream.WriteByte('\n')
			} else {
				owed = true
			}
		}
		match := func(a address, ending bool) bool {
			switch a.kind {
			case aNum:
				if ending {
					return lineno >= a.num
				}
				return lineno == a.num
			case aLast:
				return last
			}
			return a.re.Search(ps, 0) != nil
		}
		stop, deleted := false, false
		for _, c := range cmds {
			var sel bool
			switch {
			case c.a1.kind == aNone:
				sel = true
			case c.a2.kind == aNone:
				sel = match(c.a1, false)
			case c.active:
				sel = true
				if match(c.a2, true) {
					c.active = false
				}
			case match(c.a1, false):
				sel = true
				c.active = !(c.a2.kind == aNum && c.a2.num <= lineno)
			}
			if c.neg {
				sel = !sel
			}
			if !sel {
				continue
			}
			switch c.cmd {
			case 'p':
				emitPS()
			case '=':
				emit(numconv.AppendInt(nil, lineno))
				stream.WriteByte('\n')
			case 'd':
				deleted = true
			case 'q':
				stop = true
			default:
				var did bool
				if ps, did = substitute(ps, c); did && c.p {
					emitPS()
				}
			}
			if deleted || stop {
				break
			}
		}
		if !deleted && !quiet {
			emitPS()
		}
		if stop {
			break
		}
	}
	return 0
}
