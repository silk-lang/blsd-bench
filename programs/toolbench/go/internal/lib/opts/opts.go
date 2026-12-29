// Package opts is the shared POSIX-style option parser (spec/m1.md 1.5).
package opts

import (
	"strings"

	"toolb/internal/lib/diag"
)

// Parser scans args (args[0] is the command name). spec lists the option
// letters; a letter followed by ':' takes an argument.
type Parser struct {
	args   []string
	spec   string
	index  int // next argument; the first operand once scanning ends
	pos    int // position inside the current cluster, 0 if none
	failed bool

	Letter byte   // the option found by the last successful Next
	Arg    string // its argument, if it takes one
}

// New returns a parser for args with the given option spec.
func New(args []string, spec string) *Parser {
	return &Parser{args: args, spec: spec, index: 1}
}

// Next advances to the next option. It returns false when options end or
// after printing a usage diagnostic (Failed reports which).
func (p *Parser) Next() bool {
	p.Arg = ""
	if p.failed {
		return false
	}
	if p.pos == 0 {
		if p.index >= len(p.args) {
			return false
		}
		a := p.args[p.index]
		if len(a) < 2 || a[0] != '-' {
			return false
		}
		if a == "--" {
			p.index++
			return false
		}
		p.pos = 1
	}
	a := p.args[p.index]
	c := a[p.pos]
	letter := string([]byte{'-', c})
	i := strings.IndexByte(p.spec, c)
	if i < 0 || c == ':' {
		return p.fail("invalid option: ", letter)
	}
	p.Letter = c
	if i+1 < len(p.spec) && p.spec[i+1] == ':' {
		switch {
		case p.pos+1 < len(a):
			p.Arg = a[p.pos+1:]
		case p.index+1 < len(p.args):
			p.index++
			p.Arg = p.args[p.index]
		default:
			return p.fail("missing argument: ", letter)
		}
		p.index++
		p.pos = 0
		return true
	}
	p.pos++
	if p.pos == len(a) {
		p.index++
		p.pos = 0
	}
	return true
}

func (p *Parser) fail(msg, letter string) bool {
	diag.Usage(msg, letter)
	p.failed = true
	return false
}

// Opt is one parsed option.
type Opt struct {
	Letter byte
	Arg    string
}

// All parses every option and returns them in order; false after a usage
// diagnostic.
func (p *Parser) All() ([]Opt, bool) {
	var all []Opt
	for p.Next() {
		all = append(all, Opt{p.Letter, p.Arg})
	}
	return all, !p.failed
}

// Failed reports whether scanning stopped on a usage error (exit status 2).
func (p *Parser) Failed() bool { return p.failed }

// Operands returns the arguments after the options.
func (p *Parser) Operands() []string { return p.args[p.index:] }

// Single returns the one optional input operand ("-" when there is none),
// or false after reporting an extra operand.
func Single(ops []string) (string, bool) {
	switch len(ops) {
	case 0:
		return "-", true
	case 1:
		return ops[0], true
	}
	diag.ExtraOperand(ops[1])
	return "", false
}
