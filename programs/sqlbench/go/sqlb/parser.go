package sqlb

import "math"

// Parser for milestone 3 scripts (spec/m3.md sections 2 and 3). It builds
// an unresolved syntax tree; names are resolved just before each statement
// runs (section 4).

// ItemKind is the kind of a select-list item or ORDER BY key.
type ItemKind int

const (
	ItemCol ItemKind = iota
	ItemSum
	ItemCount
)

// Op is a comparison operator.
type Op int

const (
	OpEq Op = iota
	OpNe
	OpLt
	OpLe
	OpGt
	OpGe
)

// StmtKind is the kind of a statement.
type StmtKind int

const (
	StmtSelect StmtKind = iota
	StmtInsert
	StmtUpdate
	StmtBegin
	StmtCommit
	StmtRollback
)

// colRef is `ident` or `ident.ident`, resolved to (table, col).
type colRef struct {
	q, name    string // q is empty when unqualified
	qoff, noff int    // offsets of the qualifier and the column name
	off        int    // offset of the first identifier
	t, c       int    // resolution result
}

func (c *colRef) qualified() bool { return c.q != "" }

// item is a select-list item or an ORDER BY key.
type item struct {
	kind ItemKind
	col  colRef // unused for COUNT(*)
	off  int
	desc bool
}

type pred struct {
	col colRef
	op  Op
	val int64
}

type name struct {
	text string
	off  int
}

type tuple struct {
	off  int
	vals []int64
}

type setClause struct {
	name string
	off  int
	val  int64
}

// Stmt is one parsed statement.
type Stmt struct {
	Kind StmtKind
	off  int

	// SELECT
	explain  bool
	items    []item
	from     name
	join     bool
	jtable   name
	ja, jb   colRef
	where    []pred
	group    []colRef
	order    []item
	hasLimit bool
	limit    int64
	limitOff int

	// INSERT and UPDATE (where is shared with SELECT)
	table  name
	tuples []tuple
	sets   []setClause
}

type parser struct {
	sql  string
	toks []token
	pos  int
}

func (p *parser) peek() *token { return &p.toks[p.pos] }

func (p *parser) bad() error {
	return fail(1, "syntax at %d: unexpected token", p.peek().off)
}

func (p *parser) expect(k tokKind) (*token, error) {
	t := p.peek()
	if t.kind != k {
		return nil, p.bad()
	}
	p.pos++
	return t, nil
}

func (p *parser) eat(k tokKind) bool {
	if p.peek().kind == k {
		p.pos++
		return true
	}
	return false
}

func (p *parser) text(t *token) string { return p.sql[t.off : t.off+t.len] }

func (p *parser) colref() (colRef, error) {
	a, err := p.expect(tIdent)
	if err != nil {
		return colRef{}, err
	}
	if p.eat(tDot) {
		b, err := p.expect(tIdent)
		if err != nil {
			return colRef{}, err
		}
		return colRef{q: p.text(a), qoff: a.off, name: p.text(b), noff: b.off, off: a.off}, nil
	}
	return colRef{name: p.text(a), noff: a.off, off: a.off}, nil
}

func (p *parser) lit() (int64, error) {
	neg := p.eat(tMinus)
	t, err := p.expect(tInt)
	if err != nil {
		return 0, err
	}
	if !neg && t.mag > math.MaxInt64 {
		return 0, fail(1, "range at %d: integer literal too large", t.off)
	}
	if neg {
		return -int64(t.mag), nil // 2^63 wraps to math.MinInt64
	}
	return int64(t.mag), nil
}

func (p *parser) aggOrCol() (item, error) {
	t := p.peek()
	switch t.kind {
	case tSum:
		p.pos++
		if _, err := p.expect(tLParen); err != nil {
			return item{}, err
		}
		c, err := p.colref()
		if err != nil {
			return item{}, err
		}
		if _, err := p.expect(tRParen); err != nil {
			return item{}, err
		}
		return item{kind: ItemSum, col: c, off: t.off}, nil
	case tCount:
		p.pos++
		for _, k := range [...]tokKind{tLParen, tStar, tRParen} {
			if _, err := p.expect(k); err != nil {
				return item{}, err
			}
		}
		return item{kind: ItemCount, off: t.off}, nil
	case tIdent:
		c, err := p.colref()
		if err != nil {
			return item{}, err
		}
		return item{kind: ItemCol, col: c, off: c.off}, nil
	}
	return item{}, p.bad()
}

func (p *parser) preds() ([]pred, error) {
	var out []pred
	for {
		c, err := p.colref()
		if err != nil {
			return nil, err
		}
		var op Op
		switch p.peek().kind {
		case tEq:
			op = OpEq
		case tNe:
			op = OpNe
		case tLt:
			op = OpLt
		case tLe:
			op = OpLe
		case tGt:
			op = OpGt
		case tGe:
			op = OpGe
		default:
			return nil, p.bad()
		}
		p.pos++
		v, err := p.lit()
		if err != nil {
			return nil, err
		}
		out = append(out, pred{col: c, op: op, val: v})
		if !p.eat(tAnd) {
			return out, nil
		}
	}
}

func (p *parser) selectBody(s *Stmt) error {
	for {
		it, err := p.aggOrCol()
		if err != nil {
			return err
		}
		s.items = append(s.items, it)
		if !p.eat(tComma) {
			break
		}
	}
	if _, err := p.expect(tFrom); err != nil {
		return err
	}
	t, err := p.expect(tIdent)
	if err != nil {
		return err
	}
	s.from = name{p.text(t), t.off}
	if p.eat(tJoin) {
		jt, err := p.expect(tIdent)
		if err != nil {
			return err
		}
		s.join, s.jtable = true, name{p.text(jt), jt.off}
		if _, err := p.expect(tOn); err != nil {
			return err
		}
		if s.ja, err = p.colref(); err != nil {
			return err
		}
		if _, err := p.expect(tEq); err != nil {
			return err
		}
		if s.jb, err = p.colref(); err != nil {
			return err
		}
	}
	if p.eat(tWhere) {
		if s.where, err = p.preds(); err != nil {
			return err
		}
	}
	if p.eat(tGroup) {
		if _, err := p.expect(tBy); err != nil {
			return err
		}
		for {
			c, err := p.colref()
			if err != nil {
				return err
			}
			s.group = append(s.group, c)
			if !p.eat(tComma) {
				break
			}
		}
	}
	if p.eat(tOrder) {
		if _, err := p.expect(tBy); err != nil {
			return err
		}
		for {
			k, err := p.aggOrCol()
			if err != nil {
				return err
			}
			if p.eat(tDesc) {
				k.desc = true
			} else {
				p.eat(tAsc)
			}
			s.order = append(s.order, k)
			if !p.eat(tComma) {
				break
			}
		}
	}
	if p.peek().kind == tLimit {
		s.limitOff = p.peek().off
		p.pos++
		t, err := p.expect(tInt)
		if err != nil {
			return err
		}
		if t.mag > math.MaxInt64 {
			return fail(1, "range at %d: integer literal too large", t.off)
		}
		s.hasLimit, s.limit = true, int64(t.mag)
	}
	return nil
}

func (p *parser) stmt() (*Stmt, error) {
	t := p.peek()
	s := &Stmt{off: t.off}
	switch t.kind {
	case tSelect:
		p.pos++
		s.Kind = StmtSelect
		return s, p.selectBody(s)
	case tExplain:
		p.pos++
		s0, err := p.expect(tSelect)
		if err != nil {
			return nil, err
		}
		s.Kind, s.off, s.explain = StmtSelect, s0.off, true
		return s, p.selectBody(s)
	case tInsert:
		p.pos++
		s.Kind = StmtInsert
		if _, err := p.expect(tInto); err != nil {
			return nil, err
		}
		tab, err := p.expect(tIdent)
		if err != nil {
			return nil, err
		}
		s.table = name{p.text(tab), tab.off}
		if _, err := p.expect(tValues); err != nil {
			return nil, err
		}
		for {
			lp, err := p.expect(tLParen)
			if err != nil {
				return nil, err
			}
			tp := tuple{off: lp.off}
			for {
				v, err := p.lit()
				if err != nil {
					return nil, err
				}
				tp.vals = append(tp.vals, v)
				if !p.eat(tComma) {
					break
				}
			}
			if _, err := p.expect(tRParen); err != nil {
				return nil, err
			}
			s.tuples = append(s.tuples, tp)
			if !p.eat(tComma) {
				return s, nil
			}
		}
	case tUpdate:
		p.pos++
		s.Kind = StmtUpdate
		tab, err := p.expect(tIdent)
		if err != nil {
			return nil, err
		}
		s.table = name{p.text(tab), tab.off}
		if _, err := p.expect(tSet); err != nil {
			return nil, err
		}
		for {
			c, err := p.expect(tIdent)
			if err != nil {
				return nil, err
			}
			if _, err := p.expect(tEq); err != nil {
				return nil, err
			}
			v, err := p.lit()
			if err != nil {
				return nil, err
			}
			s.sets = append(s.sets, setClause{p.text(c), c.off, v})
			if !p.eat(tComma) {
				break
			}
		}
		if p.eat(tWhere) {
			if s.where, err = p.preds(); err != nil {
				return nil, err
			}
		}
		return s, nil
	case tBegin, tCommit, tRollback:
		p.pos++
		switch t.kind {
		case tBegin:
			s.Kind = StmtBegin
		case tCommit:
			s.Kind = StmtCommit
		default:
			s.Kind = StmtRollback
		}
		return s, nil
	}
	return nil, p.bad()
}

// ParseScript lexes and parses a whole script (section 3).
func ParseScript(sql string) ([]*Stmt, error) {
	toks, err := lex(sql)
	if err != nil {
		return nil, err
	}
	p := &parser{sql: sql, toks: toks}
	var out []*Stmt
	for {
		s, err := p.stmt()
		if err != nil {
			return nil, err
		}
		out = append(out, s)
		if !p.eat(tSemi) {
			break
		}
		if p.peek().kind == tEOF {
			break
		}
	}
	if _, err := p.expect(tEOF); err != nil {
		return nil, err
	}
	return out, nil
}
