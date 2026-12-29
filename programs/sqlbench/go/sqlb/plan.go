package sqlb

import (
	"math"
	"strconv"
	"strings"
)

// Resolution (spec/m3.md section 4) and planning (section 5).

var colNames = [2][]string{
	{"id", "region"},
	{"id", "customer_id", "day", "amount_cents", "status"},
}

// tc names a resolved column: table and column index.
type tc struct{ t, c int }

func (r *colRef) tc() tc { return tc{r.t, r.c} }

func colIndex(t int, lname string) int {
	for i, n := range colNames[t] {
		if n == lname {
			return i
		}
	}
	return -1
}

func tableOf(n name) (int, error) {
	t, ok := TableID(strings.ToLower(n.text))
	if !ok {
		return 0, fail(1, "unknown_table at %d: no table %s", n.off, n.text)
	}
	return t, nil
}

func hasTable(tabs []int, t int) bool {
	for _, x := range tabs {
		if x == t {
			return true
		}
	}
	return false
}

// resolve resolves c against the FROM tables (section 4.1 step 3).
func (r *colRef) resolve(tabs []int) error {
	lname := strings.ToLower(r.name)
	if r.qualified() {
		t, ok := TableID(strings.ToLower(r.q))
		if !ok || !hasTable(tabs, t) {
			return fail(1, "unknown_table at %d: no table %s in FROM", r.qoff, r.q)
		}
		c := colIndex(t, lname)
		if c < 0 {
			return fail(1, "unknown_column at %d: no column %s", r.noff, r.name)
		}
		r.t, r.c = t, c
		return nil
	}
	hits := 0
	for _, t := range tabs {
		if c := colIndex(t, lname); c >= 0 {
			r.t, r.c = t, c
			hits++
		}
	}
	if hits == 0 {
		return fail(1, "unknown_column at %d: no column %s", r.off, r.name)
	}
	if hits > 1 {
		return fail(1, "ambiguous_column at %d: column %s is ambiguous", r.off, r.name)
	}
	return nil
}

func semantic(off int, msg string) error { return fail(1, "semantic at %d: %s", off, msg) }

func isCol(c *colRef, q, n string) bool {
	return c.qualified() && strings.ToLower(c.q) == q && strings.ToLower(c.name) == n
}

// sameAgg reports whether two aggregate items have the same function and
// column.
func sameAgg(a, b *item) bool {
	return a.kind == b.kind && (a.kind == ItemCount || a.col.tc() == b.col.tc())
}

type accKind int

const (
	accScan accKind = iota
	accLookup
	accRange
)

// access is a table's access path and its remaining filters (section 5.1).
type access struct {
	table  int
	kind   accKind
	lo, hi int64
	filt   []pred
}

func accessFor(table int, preds []pred) access {
	a := access{table: table, lo: math.MinInt64, hi: math.MaxInt64}
	narrowed := false
	for i := range preds {
		p := &preds[i]
		if p.col.t != table {
			continue
		}
		a.filt = append(a.filt, *p)
		if p.col.c != ColID {
			continue
		}
		k := p.val
		switch p.op {
		case OpEq:
			a.lo, a.hi, narrowed = max(a.lo, k), min(a.hi, k), true
		case OpGe:
			a.lo, narrowed = max(a.lo, k), true
		case OpGt:
			narrowed = true
			if k == math.MaxInt64 {
				a.lo, a.hi = math.MaxInt64, math.MinInt64
			} else {
				a.lo = max(a.lo, k+1)
			}
		case OpLe:
			a.hi, narrowed = min(a.hi, k), true
		case OpLt:
			narrowed = true
			if k == math.MinInt64 {
				a.lo, a.hi = math.MaxInt64, math.MinInt64
			} else {
				a.hi = min(a.hi, k-1)
			}
		}
	}
	switch {
	case !narrowed:
		a.kind = accScan
	case a.lo == a.hi:
		a.kind = accLookup
	default:
		a.kind = accRange
	}
	return a
}

func (a *access) text(b []byte) []byte {
	switch a.kind {
	case accScan:
		b = append(b, "scan"...)
	case accLookup:
		b = append(b, "lookup "...)
		b = strconv.AppendInt(b, a.lo, 10)
	default:
		b = append(b, "range "...)
		b = strconv.AppendInt(b, a.lo, 10)
		b = append(b, ' ')
		b = strconv.AppendInt(b, a.hi, 10)
	}
	if len(a.filt) > 0 {
		b = append(b, " filter "...)
		b = strconv.AppendInt(b, int64(len(a.filt)), 10)
	}
	return b
}

// sortKey is one key of the sort operator. For a column key, col is the
// column; with aggregation, idx is its position in the distinct group
// columns. For an aggregate key, idx is the matching select-list item.
type sortKey struct {
	agg  bool
	col  tc
	idx  int
	desc bool
}

// selectPlan is a resolved and planned SELECT.
type selectPlan struct {
	s           *Stmt
	driving     int
	join        bool
	drive       access
	build       access
	aggregating bool
	gcols       []tc  // distinct group columns, first-occurrence order
	itemIdx     []int // per plain item with aggregation: index into gcols
	sortKeys    []sortKey
	explain     []byte
}

func gIndex(gcols []tc, c tc) int {
	for i, g := range gcols {
		if g == c {
			return i
		}
	}
	return -1
}

// planSelect resolves s (section 4.1) and plans it (section 5).
func planSelect(s *Stmt) (*selectPlan, error) {
	from, err := tableOf(s.from)
	if err != nil {
		return nil, err
	}
	tabs := []int{from}
	if s.join {
		jt, err := tableOf(s.jtable)
		if err != nil {
			return nil, err
		}
		if !(from == TableOrders && jt == TableCustomers) {
			return nil, semantic(s.jtable.off, "only orders JOIN customers is supported")
		}
		tabs = append(tabs, jt)
		a, b := &s.ja, &s.jb
		ok := (isCol(a, "orders", "customer_id") && isCol(b, "customers", "id")) ||
			(isCol(b, "orders", "customer_id") && isCol(a, "customers", "id"))
		if !ok {
			return nil, semantic(a.off, "join condition must be orders.customer_id = customers.id")
		}
	}
	for i := range s.items {
		if s.items[i].kind != ItemCount {
			if err := s.items[i].col.resolve(tabs); err != nil {
				return nil, err
			}
		}
	}
	if s.join {
		if err := s.ja.resolve(tabs); err != nil {
			return nil, err
		}
		if err := s.jb.resolve(tabs); err != nil {
			return nil, err
		}
	}
	for i := range s.where {
		if err := s.where[i].col.resolve(tabs); err != nil {
			return nil, err
		}
	}
	for i := range s.group {
		if err := s.group[i].resolve(tabs); err != nil {
			return nil, err
		}
	}
	for i := range s.order {
		if s.order[i].kind != ItemCount {
			if err := s.order[i].col.resolve(tabs); err != nil {
				return nil, err
			}
		}
	}

	pl := &selectPlan{s: s, driving: from, join: s.join}
	for i := range s.group {
		if gIndex(pl.gcols, s.group[i].tc()) < 0 {
			pl.gcols = append(pl.gcols, s.group[i].tc())
		}
	}
	naggs := 0
	for i := range s.items {
		if s.items[i].kind != ItemCol {
			naggs++
		}
	}
	grouped := len(s.group) > 0
	pl.itemIdx = make([]int, len(s.items))
	for i := range s.items {
		it := &s.items[i]
		if it.kind != ItemCol {
			continue
		}
		pl.itemIdx[i] = gIndex(pl.gcols, it.col.tc())
		if grouped && pl.itemIdx[i] < 0 {
			return nil, semantic(it.off, "column is not a group column")
		}
		if !grouped && naggs > 0 {
			return nil, semantic(it.off, "plain column next to an aggregate")
		}
	}
	aggOnly := naggs > 0 && !grouped
	for i := range s.order {
		k := &s.order[i]
		if aggOnly {
			return nil, semantic(k.off, "ORDER BY on a single aggregate row")
		}
		if k.kind != ItemCol {
			found := false
			for j := range s.items {
				if s.items[j].kind != ItemCol && sameAgg(&s.items[j], k) {
					found = true
					break
				}
			}
			if !found {
				return nil, semantic(k.off, "aggregate key is not in the select list")
			}
		} else if grouped && gIndex(pl.gcols, k.col.tc()) < 0 {
			return nil, semantic(k.off, "key is not a group column")
		}
	}
	if s.hasLimit && len(s.order) == 0 {
		return nil, semantic(s.limitOff, "LIMIT needs ORDER BY")
	}
	pl.aggregating = naggs > 0 || grouped

	// Access paths.
	pl.drive = accessFor(from, s.where)
	if s.join {
		pl.build = accessFor(TableCustomers, s.where)
	}

	// Sort keys: explicit, then implicit tie-breakers (section 5.2).
	sortNeeded := len(s.order) > 0
	if sortNeeded && !pl.aggregating {
		k0 := &s.order[0]
		if k0.kind == ItemCol && k0.col.tc() == (tc{from, ColID}) && !k0.desc {
			sortNeeded = false
		}
	}
	var keys []sortKey
	var explicit []tc
	for i := range s.order {
		k := &s.order[i]
		sk := sortKey{agg: k.kind != ItemCol, desc: k.desc}
		if sk.agg {
			for j := range s.items {
				if s.items[j].kind != ItemCol && sameAgg(&s.items[j], k) {
					sk.idx = j
					break
				}
			}
		} else {
			sk.col = k.col.tc()
			sk.idx = gIndex(pl.gcols, sk.col)
			explicit = append(explicit, sk.col)
		}
		keys = append(keys, sk)
	}
	isExplicit := func(c tc) bool {
		for _, e := range explicit {
			if e == c {
				return true
			}
		}
		return false
	}
	if pl.aggregating {
		for i := range s.group {
			g := s.group[i].tc()
			if !isExplicit(g) {
				keys = append(keys, sortKey{col: g, idx: gIndex(pl.gcols, g)})
			}
		}
	} else if id := (tc{from, ColID}); !isExplicit(id) {
		keys = append(keys, sortKey{col: id})
	}
	if sortNeeded {
		pl.sortKeys = keys
	}

	// EXPLAIN text.
	var b []byte
	if s.join {
		b = append(b, "build customers "...)
		b = pl.build.text(b)
		b = append(b, "\nprobe orders "...)
		b = pl.drive.text(b)
	} else {
		b = append(b, "from "...)
		b = append(b, tables[from].name...)
		b = append(b, ' ')
		b = pl.drive.text(b)
	}
	b = append(b, '\n')
	if pl.aggregating {
		b = append(b, "aggregate keys="...)
		b = strconv.AppendInt(b, int64(len(s.group)), 10)
		b = append(b, " aggs="...)
		b = strconv.AppendInt(b, int64(naggs), 10)
		b = append(b, '\n')
	}
	if sortNeeded {
		b = append(b, "sort keys="...)
		b = strconv.AppendInt(b, int64(len(keys)), 10)
		b = append(b, '\n')
	}
	if s.hasLimit {
		b = append(b, "limit "...)
		b = strconv.AppendInt(b, s.limit, 10)
		b = append(b, '\n')
	}
	b = append(b, "output columns="...)
	b = strconv.AppendInt(b, int64(len(s.items)), 10)
	b = append(b, '\n')
	pl.explain = b
	return pl, nil
}
