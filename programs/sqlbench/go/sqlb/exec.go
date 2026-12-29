package sqlb

import (
	"bufio"
	"cmp"
	"math"
	"slices"
	"strconv"
	"strings"
)

// Execution of milestone 3 scripts (spec/m3.md sections 5.2 and 6).

// bufRow is a row in a write buffer; isNew marks keys not in the tree.
type bufRow struct {
	row   Row
	isNew bool
}

// tableBuf is one table's write buffer (section 6.1): a hash map from key
// to the row's new value, plus the new keys in a list that is re-sorted
// only when it changed.
type tableBuf struct {
	rows     map[int64]bufRow
	newKeys  []int64
	unsorted bool
}

// sortedNew returns the new keys in ascending order.
func (b *tableBuf) sortedNew() []int64 {
	if b.unsorted {
		slices.Sort(b.newKeys)
		b.unsorted = false
	}
	return b.newKeys
}

type txn struct {
	t [2]tableBuf
}

func newTxn() *txn {
	x := &txn{}
	for i := range x.t {
		x.t[i].rows = make(map[int64]bufRow)
	}
	return x
}

func (x *txn) empty() bool { return len(x.t[0].rows) == 0 && len(x.t[1].rows) == 0 }

// Engine runs the statements of one script against an open database.
type Engine struct {
	db  *DB
	txn *txn // explicit transaction, or nil
	out *bufio.Writer
	tmp []byte
}

// NewEngine returns an engine writing results to out.
func NewEngine(db *DB, out *bufio.Writer) *Engine {
	return &Engine{db: db, out: out}
}

// lookup finds key k through the write buffer of x (section 6.1). count
// says whether a found row counts toward rows_visited.
func (e *Engine) lookup(x *txn, table int, k int64, row *Row, count bool) (bool, error) {
	if x != nil {
		if br, ok := x.t[table].rows[k]; ok {
			if count {
				e.db.Stats.RowsVisited++
			}
			*row = br.row
			return true, nil
		}
	}
	leaf, i, err := e.db.Lookup(table, k)
	if err != nil || leaf == nil {
		return false, err
	}
	ti := &tables[table]
	getRow(leaf.buf[pageBody+i*ti.rowBytes:], row, ti.cols)
	if count {
		e.db.Stats.RowsVisited++
	}
	return true, nil
}

// rowIter is a pull iterator over rows of one table.
type rowIter interface {
	Next(row *Row) (bool, error)
}

// lookupIter returns the row with key k, if any; the lookup runs on the
// first pull.
type lookupIter struct {
	e     *Engine
	x     *txn
	table int
	k     int64
	done  bool
}

func (it *lookupIter) Next(row *Row) (bool, error) {
	if it.done {
		return false, nil
	}
	it.done = true
	return it.e.lookup(it.x, it.table, it.k, row, true)
}

// lazyScan starts a full scan on the first pull.
type lazyScan struct {
	db    *DB
	table int
	s     *Scan
}

func (it *lazyScan) Next(row *Row) (bool, error) {
	if it.s == nil {
		it.s = it.db.NewScan(it.table)
	}
	return it.s.Next(row)
}

// mergeIter merges tree rows with a write buffer (section 6.1): tree rows
// are replaced by their buffered version, and buffered new keys in
// [lo, hi] are merged in key order. It holds at most one pulled tree row.
type mergeIter struct {
	db      *DB
	base    rowIter
	buf     *tableBuf
	newKeys []int64 // new keys within [lo, hi], ascending
	ni      int
	pending Row
	have    bool // pending holds a row
	done    bool // base is exhausted
}

func (it *mergeIter) Next(row *Row) (bool, error) {
	if !it.have && !it.done {
		ok, err := it.base.Next(&it.pending)
		if err != nil {
			return false, err
		}
		it.have, it.done = ok, !ok
	}
	haveNew := it.ni < len(it.newKeys)
	if !it.have && !haveNew {
		return false, nil
	}
	if !it.have || (haveNew && it.newKeys[it.ni] < it.pending[ColID]) {
		*row = it.buf.rows[it.newKeys[it.ni]].row
		it.ni++
		it.db.Stats.RowsVisited++
		return true, nil
	}
	it.have = false
	if br, ok := it.buf.rows[it.pending[ColID]]; ok {
		*row = br.row
	} else {
		*row = it.pending
	}
	return true, nil
}

// open returns the access path of a as an iterator through the write
// buffer of x.
func (e *Engine) open(x *txn, a *access) rowIter {
	if a.kind == accLookup {
		return &lookupIter{e: e, x: x, table: a.table, k: a.lo}
	}
	var base rowIter
	lo, hi := int64(math.MinInt64), int64(math.MaxInt64)
	if a.kind == accScan {
		base = &lazyScan{db: e.db, table: a.table}
	} else {
		lo, hi = a.lo, a.hi
		base = e.db.NewRangeIter(a.table, lo, hi)
	}
	if x == nil || len(x.t[a.table].rows) == 0 {
		return base
	}
	b := &x.t[a.table]
	var keys []int64
	if lo <= hi {
		all := b.sortedNew()
		i, _ := slices.BinarySearch(all, lo)
		j := i
		for j < len(all) && all[j] <= hi {
			j++
		}
		keys = all[i:j]
	}
	return &mergeIter{db: e.db, base: base, buf: b, newKeys: keys}
}

func passes(r *Row, filt []pred) bool {
	for i := range filt {
		p := &filt[i]
		v := r[p.col.c]
		var ok bool
		switch p.op {
		case OpEq:
			ok = v == p.val
		case OpNe:
			ok = v != p.val
		case OpLt:
			ok = v < p.val
		case OpLe:
			ok = v <= p.val
		case OpGt:
			ok = v > p.val
		default:
			ok = v >= p.val
		}
		if !ok {
			return false
		}
	}
	return true
}

// filterIter applies an access path's filters.
type filterIter struct {
	in   rowIter
	filt []pred
}

func (it *filterIter) Next(row *Row) (bool, error) {
	for {
		ok, err := it.in.Next(row)
		if !ok || err != nil {
			return false, err
		}
		if passes(row, it.filt) {
			return true, nil
		}
	}
}

// jrow is a row of the select pipeline, indexed by table id.
type jrow [2]Row

func (r *jrow) val(c tc) int64 { return r[c.t][c.c] }

// source is the top of the scan/join pipeline.
type source interface {
	Next(r *jrow) (bool, error)
}

type tableSource struct {
	in    filterIter
	table int
}

func (s *tableSource) Next(r *jrow) (bool, error) { return s.in.Next(&r[s.table]) }

// hashJoin builds a hash map on customers.id from the build side on the
// first pull, then streams probe rows (section 5.2).
type hashJoin struct {
	build, probe filterIter
	ht           map[int64]Row
}

func (j *hashJoin) Next(r *jrow) (bool, error) {
	if j.ht == nil {
		j.ht = make(map[int64]Row)
		var c Row
		for {
			ok, err := j.build.Next(&c)
			if err != nil {
				return false, err
			}
			if !ok {
				break
			}
			j.ht[c[ColID]] = c
		}
	}
	for {
		ok, err := j.probe.Next(&r[TableOrders])
		if !ok || err != nil {
			return false, err
		}
		if c, found := j.ht[r[TableOrders][ColCustomerID]]; found {
			r[TableCustomers] = c
			return true, nil
		}
	}
}

func (e *Engine) i64(v int64) {
	e.tmp = strconv.AppendInt(e.tmp[:0], v, 10)
	e.out.Write(e.tmp)
}

// maxGroupCols is the number of distinct columns over both tables.
const maxGroupCols = 7

type gkey [maxGroupCols]int64

type group struct {
	key  gkey
	rows int64
	acc  []int64
}

func cmpKeys(keys []sortKey, va, vb func(k *sortKey) int64) int {
	for i := range keys {
		k := &keys[i]
		c := cmp.Compare(va(k), vb(k))
		if c != 0 {
			if k.desc {
				return -c
			}
			return c
		}
	}
	return 0
}

func (e *Engine) runSelect(pl *selectPlan) error {
	s := pl.s
	if s.hasLimit && s.limit == 0 {
		return nil
	}
	x := e.txn
	var src source
	if pl.join {
		src = &hashJoin{
			build: filterIter{e.open(x, &pl.build), pl.build.filt},
			probe: filterIter{e.open(x, &pl.drive), pl.drive.filt},
		}
	} else {
		src = &tableSource{filterIter{e.open(x, &pl.drive), pl.drive.filt}, pl.driving}
	}
	if pl.aggregating {
		return e.aggregate(pl, src)
	}
	if pl.sortKeys != nil {
		var rows []jrow
		var r jrow
		for {
			ok, err := src.Next(&r)
			if err != nil {
				return err
			}
			if !ok {
				break
			}
			rows = append(rows, r)
		}
		keys := pl.sortKeys
		slices.SortFunc(rows, func(a, b jrow) int {
			return cmpKeys(keys, func(k *sortKey) int64 { return a.val(k.col) },
				func(k *sortKey) int64 { return b.val(k.col) })
		})
		if s.hasLimit && int64(len(rows)) > s.limit {
			rows = rows[:s.limit]
		}
		for i := range rows {
			e.emitRow(s, &rows[i])
		}
		return nil
	}
	var r jrow
	var n int64
	for {
		ok, err := src.Next(&r)
		if !ok || err != nil {
			return err
		}
		e.emitRow(s, &r)
		n++
		if s.hasLimit && n >= s.limit {
			return nil
		}
	}
}

func (e *Engine) emitRow(s *Stmt, r *jrow) {
	for i := range s.items {
		if i > 0 {
			e.out.WriteByte(',')
		}
		e.i64(r.val(s.items[i].col.tc()))
	}
	e.out.WriteByte('\n')
}

// aggregate is hash aggregation keyed by the distinct group columns.
func (e *Engine) aggregate(pl *selectPlan, src source) error {
	s := pl.s
	items := s.items
	var groups []*group
	index := make(map[gkey]int)
	if len(s.group) == 0 {
		groups = append(groups, &group{acc: make([]int64, len(items))})
	}
	var r jrow
	for {
		ok, err := src.Next(&r)
		if err != nil {
			return err
		}
		if !ok {
			break
		}
		var g *group
		if len(s.group) == 0 {
			g = groups[0]
		} else {
			var key gkey
			for i, c := range pl.gcols {
				key[i] = r.val(c)
			}
			i, found := index[key]
			if !found {
				i = len(groups)
				index[key] = i
				groups = append(groups, &group{key: key, acc: make([]int64, len(items))})
			}
			g = groups[i]
		}
		g.rows++
		for i := range items {
			it := &items[i]
			switch it.kind {
			case ItemSum:
				a, b := g.acc[i], r.val(it.col.tc())
				sum := a + b
				if (b > 0 && sum < a) || (b < 0 && sum > a) {
					return fail(1, "overflow at %d: integer overflow in SUM", it.off)
				}
				g.acc[i] = sum
			case ItemCount:
				g.acc[i]++
			}
		}
	}
	if keys := pl.sortKeys; keys != nil {
		val := func(g *group) func(k *sortKey) int64 {
			return func(k *sortKey) int64 {
				if k.agg {
					return g.acc[k.idx]
				}
				return g.key[k.idx]
			}
		}
		slices.SortFunc(groups, func(a, b *group) int { return cmpKeys(keys, val(a), val(b)) })
	}
	if s.hasLimit && int64(len(groups)) > s.limit {
		groups = groups[:s.limit]
	}
	for _, g := range groups {
		for i := range items {
			if i > 0 {
				e.out.WriteByte(',')
			}
			switch {
			case items[i].kind == ItemCol:
				e.i64(g.key[pl.itemIdx[i]])
			case items[i].kind == ItemSum && g.rows == 0:
				e.out.WriteString("NULL")
			default:
				e.i64(g.acc[i])
			}
		}
		e.out.WriteByte('\n')
	}
	return nil
}

func constraint(off int, msg string) error { return fail(1, "constraint at %d: %s", off, msg) }

func (e *Engine) insert(s *Stmt, x *txn) error {
	table, err := tableOf(s.table)
	if err != nil {
		return err
	}
	ncols := tables[table].cols
	for i := range s.tuples {
		if len(s.tuples[i].vals) != ncols {
			return semantic(s.tuples[i].off, "wrong number of values")
		}
	}
	var row, tmp Row
	for i := range s.tuples {
		tp := &s.tuples[i]
		copy(row[:], tp.vals)
		if row[ColID] < 1 {
			return constraint(tp.off, "id must be positive")
		}
		if table == TableOrders {
			found, err := e.lookup(x, TableCustomers, row[ColCustomerID], &tmp, false)
			if err != nil {
				return err
			}
			if !found {
				return constraint(tp.off, "unknown customer")
			}
		}
		found, err := e.lookup(x, table, row[ColID], &tmp, false)
		if err != nil {
			return err
		}
		if found {
			return constraint(tp.off, "duplicate id")
		}
		b := &x.t[table]
		b.rows[row[ColID]] = bufRow{row, true}
		b.newKeys = append(b.newKeys, row[ColID])
		b.unsorted = true
	}
	return nil
}

type setCol struct {
	c   int
	val int64
}

func (e *Engine) update(s *Stmt, x *txn) error {
	table, err := tableOf(s.table)
	if err != nil {
		return err
	}
	sets := make([]setCol, 0, len(s.sets))
	for i := range s.sets {
		sc := &s.sets[i]
		c := colIndex(table, strings.ToLower(sc.name))
		if c < 0 {
			return fail(1, "unknown_column at %d: no column %s", sc.off, sc.name)
		}
		if c == ColID {
			return semantic(sc.off, "cannot update id")
		}
		for _, prev := range sets {
			if prev.c == c {
				return semantic(sc.off, "column set twice")
			}
		}
		sets = append(sets, setCol{c, sc.val})
	}
	tabs := []int{table}
	for i := range s.where {
		if err := s.where[i].col.resolve(tabs); err != nil {
			return err
		}
	}
	a := accessFor(table, s.where)
	in := filterIter{e.open(x, &a), a.filt}
	var rows []Row
	var r Row
	for {
		ok, err := in.Next(&r)
		if err != nil {
			return err
		}
		if !ok {
			break
		}
		rows = append(rows, r)
	}
	b := &x.t[table]
	var tmp Row
	for i := range rows {
		old := &rows[i]
		nr := *old
		for _, sc := range sets {
			nr[sc.c] = sc.val
		}
		if table == TableOrders && nr[ColCustomerID] != old[ColCustomerID] {
			found, err := e.lookup(x, TableCustomers, nr[ColCustomerID], &tmp, false)
			if err != nil {
				return err
			}
			if !found {
				return constraint(s.off, "unknown customer")
			}
		}
		br := b.rows[nr[ColID]] // keeps isNew of a key inserted in this transaction
		br.row = nr
		b.rows[nr[ColID]] = br
	}
	return nil
}

// commit applies the buffer to the trees and flushes (section 6.4).
func (e *Engine) commit(x *txn) error {
	if x.empty() {
		return nil
	}
	for table := range x.t {
		b := &x.t[table]
		keys := make([]int64, 0, len(b.rows))
		for k := range b.rows {
			keys = append(keys, k)
		}
		slices.Sort(keys)
		for _, k := range keys {
			br := b.rows[k]
			var err error
			if br.isNew {
				err = e.db.Insert(table, &br.row)
			} else {
				err = e.db.UpdateInPlace(table, &br.row)
			}
			if err != nil {
				return err
			}
		}
	}
	return e.db.Flush()
}

// Run executes one statement.
func (e *Engine) Run(s *Stmt) error {
	switch s.Kind {
	case StmtBegin:
		if e.txn != nil {
			return fail(1, "txn at %d: transaction already open", s.off)
		}
		e.txn = newTxn()
	case StmtCommit:
		if e.txn == nil {
			return fail(1, "txn at %d: no open transaction", s.off)
		}
		x := e.txn
		e.txn = nil
		return e.commit(x)
	case StmtRollback:
		if e.txn == nil {
			return fail(1, "txn at %d: no open transaction", s.off)
		}
		e.txn = nil
	case StmtSelect:
		pl, err := planSelect(s)
		if err != nil {
			return err
		}
		if s.explain {
			e.out.Write(pl.explain)
			return nil
		}
		return e.runSelect(pl)
	default:
		x := e.txn
		if x == nil {
			x = newTxn()
		}
		var err error
		if s.Kind == StmtInsert {
			err = e.insert(s, x)
		} else {
			err = e.update(s, x)
		}
		if err != nil {
			return err
		}
		if e.txn == nil {
			return e.commit(x)
		}
	}
	return nil
}
