package sqlb

import (
	"math"
	"strings"
)

type tokKind int

const (
	tEOF tokKind = iota
	tIdent
	tInt
	tComma
	tLParen
	tRParen
	tStar
	tSemi
	tEq
	tNe
	tLt
	tLe
	tGt
	tGe
	tMinus
	tSelect
	tFrom
	tWhere
	tAnd
	tGroup
	tBy
	tOrder
	tAsc
	tSum
	tCount
	tDot
	tDesc
	tJoin
	tOn
	tLimit
	tInsert
	tInto
	tValues
	tUpdate
	tSet
	tBegin
	tCommit
	tRollback
	tExplain
)

type token struct {
	kind     tokKind
	off, len int
	mag      uint64
}

var keywords = map[string]tokKind{
	"select": tSelect, "from": tFrom, "where": tWhere, "and": tAnd, "group": tGroup,
	"by": tBy, "order": tOrder, "asc": tAsc, "sum": tSum, "count": tCount,
	"desc": tDesc, "join": tJoin, "on": tOn, "limit": tLimit, "insert": tInsert, "into": tInto,
	"values": tValues, "update": tUpdate, "set": tSet, "begin": tBegin, "commit": tCommit,
	"rollback": tRollback, "explain": tExplain,
}

func isAlpha(c byte) bool { return (c >= 'a' && c <= 'z') || (c >= 'A' && c <= 'Z') || c == '_' }
func isDigit(c byte) bool { return c >= '0' && c <= '9' }

func lex(sql string) ([]token, error) {
	var toks []token
	i := 0
	for {
		for i < len(sql) && (sql[i] == ' ' || sql[i] == '\t' || sql[i] == '\r' || sql[i] == '\n') {
			i++
		}
		t := token{off: i}
		if i == len(sql) {
			t.kind = tEOF
			toks = append(toks, t)
			return toks, nil
		}
		c := sql[i]
		switch {
		case isAlpha(c):
			for i < len(sql) && (isAlpha(sql[i]) || isDigit(sql[i])) {
				i++
			}
			t.kind = tIdent
			if k, ok := keywords[strings.ToLower(sql[t.off:i])]; ok {
				t.kind = k
			}
		case isDigit(c):
			over := false
			for i < len(sql) && isDigit(sql[i]) {
				dig := uint64(sql[i] - '0')
				if t.mag > (uint64(math.MaxInt64)+1-dig)/10 {
					over = true
				}
				if !over {
					t.mag = t.mag*10 + dig
				}
				i++
			}
			if over {
				return nil, fail(1, "range at %d: integer literal too large", t.off)
			}
			t.kind = tInt
		default:
			i++
			switch c {
			case ',':
				t.kind = tComma
			case '(':
				t.kind = tLParen
			case ')':
				t.kind = tRParen
			case '*':
				t.kind = tStar
			case ';':
				t.kind = tSemi
			case '=':
				t.kind = tEq
			case '-':
				t.kind = tMinus
			case '.':
				t.kind = tDot
			case '!':
				if i < len(sql) && sql[i] == '=' {
					i++
					t.kind = tNe
				} else {
					return nil, fail(1, "lex at %d: unexpected character", t.off)
				}
			case '<':
				t.kind = tLt
				if i < len(sql) && sql[i] == '=' {
					i++
					t.kind = tLe
				} else if i < len(sql) && sql[i] == '>' {
					i++
					t.kind = tNe
				}
			case '>':
				t.kind = tGt
				if i < len(sql) && sql[i] == '=' {
					i++
					t.kind = tGe
				}
			default:
				return nil, fail(1, "lex at %d: unexpected character", t.off)
			}
		}
		t.len = i - t.off
		toks = append(toks, t)
	}
}
