package sqlb

// B+ tree over the pager (format.md sections 5 and 6).

// ErrDuplicate is returned by Insert when the key is already present.
var ErrDuplicate = fail(2, "duplicate id")

type pathEntry struct {
	fr  *frame
	idx int // child index taken
}

// upperBound is the number of keys in internal page b that are <= x.
func upperBound(b []byte, x int64) int {
	lo, hi := 0, pgCount(b)
	for lo < hi {
		mid := int(uint(lo+hi) >> 1)
		if intKey(b, mid) <= x {
			lo = mid + 1
		} else {
			hi = mid
		}
	}
	return lo
}

// lowerBound is the index of the first row in leaf b with id >= x.
func lowerBound(b []byte, rb int, x int64) int {
	lo, hi := 0, pgCount(b)
	for lo < hi {
		mid := int(uint(lo+hi) >> 1)
		if leafKey(b, rb, mid) < x {
			lo = mid + 1
		} else {
			hi = mid
		}
	}
	return lo
}

// descend fetches the root-to-leaf path for x, recording internal pages in
// path, and returns the number of path entries and the leaf frame.
func (db *DB) descend(table int, x int64, path *[MaxDepth]pathEntry) (int, *frame, error) {
	t := &db.hdr.t[table]
	p := t.root
	n := 0
	for level := uint32(1); level < t.depth; level++ {
		fr, err := db.fetch(p, table, kindInternal)
		if err != nil {
			return 0, nil, err
		}
		i := upperBound(fr.buf[:], x)
		path[n] = pathEntry{fr, i}
		n++
		p = intChild(fr.buf[:], i)
	}
	leaf, err := db.fetch(p, table, kindLeaf)
	return n, leaf, err
}

// Lookup finds key x. It returns the leaf frame and row index, or nil if
// the key is absent. It does not count rows_visited.
func (db *DB) Lookup(table int, x int64) (*frame, int, error) {
	if db.hdr.t[table].root == 0 {
		return nil, 0, nil
	}
	var path [MaxDepth]pathEntry
	_, leaf, err := db.descend(table, x, &path)
	if err != nil {
		return nil, 0, err
	}
	rb := tables[table].rowBytes
	i := lowerBound(leaf.buf[:], rb, x)
	if i < pgCount(leaf.buf[:]) && leafKey(leaf.buf[:], rb, i) == x {
		return leaf, i, nil
	}
	return nil, 0, nil
}

// Get is a primary-key lookup that counts a found row as visited.
func (db *DB) Get(table int, x int64, row *Row) (bool, error) {
	leaf, i, err := db.Lookup(table, x)
	if err != nil || leaf == nil {
		return false, err
	}
	ti := &tables[table]
	getRow(leaf.buf[pageBody+i*ti.rowBytes:], row, ti.cols)
	db.Stats.RowsVisited++
	return true, nil
}

// Insert adds row to table, splitting pages as in format.md section 6.
func (db *DB) Insert(table int, row *Row) error {
	t := &db.hdr.t[table]
	ti := &tables[table]
	rb, lc := ti.rowBytes, ti.lc
	x := row[ColID]
	if t.root == 0 {
		fr, err := db.allocate()
		if err != nil {
			return err
		}
		b := fr.buf[:]
		initPage(b, kindLeaf, table)
		setCount(b, 1)
		putRow(b[pageBody:], row, ti.cols)
		t.root, t.first, t.depth, t.rows = fr.page, fr.page, 1, 1
		return nil
	}
	var path [MaxDepth]pathEntry
	np, leaf, err := db.descend(table, x, &path)
	if err != nil {
		return err
	}
	b := leaf.buf[:]
	n := pgCount(b)
	i := lowerBound(b, rb, x)
	if i < n && leafKey(b, rb, i) == x {
		return ErrDuplicate
	}
	leaf.dirty = true
	off := pageBody + i*rb
	if n < lc {
		copy(b[off+rb:pageBody+(n+1)*rb], b[off:pageBody+n*rb])
		putRow(b[off:], row, ti.cols)
		setCount(b, n+1)
		t.rows++
		return nil
	}

	// Leaf split: stage the LC + 1 rows in order, left keeps the first L.
	if db.scratch == nil {
		db.scratch = make([]byte, PageSize)
	}
	s := db.scratch[:(lc+1)*rb]
	copy(s, b[pageBody:off])
	putRow(s[i*rb:], row, ti.cols)
	copy(s[(i+1)*rb:], b[off:pageBody+n*rb])
	half := (lc + 1) / 2
	right, err := db.allocate()
	if err != nil {
		return err
	}
	copy(b[pageBody:], s[:half*rb])
	clear(b[pageBody+half*rb : pageBody+n*rb])
	setCount(b, half)
	rbuf := right.buf[:]
	initPage(rbuf, kindLeaf, table)
	setCount(rbuf, lc+1-half)
	setLeafNext(rbuf, leafNext(b))
	copy(rbuf[pageBody:], s[half*rb:])
	setLeafNext(b, right.page)
	db.Stats.LeafSplits++

	sep, child, left := leafKey(rbuf, rb, 0), right.page, leaf.page
	for np > 0 {
		np--
		e := path[np]
		e.fr.dirty = true
		pb := e.fr.buf[:]
		k := pgCount(pb)
		ci := e.idx
		po := 40 + 16*ci // the (key, child) pair for the new separator
		if k < IC {
			copy(pb[po+16:40+16*(k+1)], pb[po:40+16*k])
			le.PutUint64(pb[po:], uint64(sep))
			le.PutUint64(pb[po+8:], child)
			setCount(pb, k+1)
			t.rows++
			return nil
		}
		// Internal split: stage child 0 plus IC + 1 (key, child) pairs,
		// as bytes 32.. of a page would hold them.
		s := db.scratch[:8+16*(k+1)]
		so := po - pageBody
		copy(s, pb[pageBody:po])
		le.PutUint64(s[so:], uint64(sep))
		le.PutUint64(s[so+8:], child)
		copy(s[so+16:], pb[po:40+16*k])
		m := (IC + 1) / 2
		copy(pb[pageBody:], s[:8+16*m])
		clear(pb[40+16*m : 40+16*k])
		setCount(pb, m)
		sep = int64(le.Uint64(s[8+16*m:]))
		rnode, err := db.allocate()
		if err != nil {
			return err
		}
		rbuf := rnode.buf[:]
		initPage(rbuf, kindInternal, table)
		setCount(rbuf, IC-m)
		copy(rbuf[pageBody:], s[16+16*m:])
		child, left = rnode.page, e.fr.page
		db.Stats.InternalSplits++
	}
	// Root split.
	root, err := db.allocate()
	if err != nil {
		return err
	}
	rbuf = root.buf[:]
	initPage(rbuf, kindInternal, table)
	setCount(rbuf, 1)
	le.PutUint64(rbuf[pageBody:], left)
	le.PutUint64(rbuf[40:], uint64(sep))
	le.PutUint64(rbuf[48:], child)
	t.root = root.page
	t.depth++
	db.Stats.RootSplits++
	t.rows++
	return nil
}

// UpdateInPlace overwrites the existing row with row's id (spec/m3.md
// section 6.4): descend as a lookup, overwrite the row, mark the leaf dirty.
func (db *DB) UpdateInPlace(table int, row *Row) error {
	leaf, i, err := db.Lookup(table, row[ColID])
	if err != nil {
		return err
	}
	if leaf == nil {
		return fail(2, "format: updated key %d not found", row[ColID])
	}
	ti := &tables[table]
	putRow(leaf.buf[pageBody+i*ti.rowBytes:], row, ti.cols)
	leaf.dirty = true
	return nil
}

// RangeIter returns the rows with lo <= id <= hi in ascending order
// (section 5). Pages are fetched only when the next row is pulled.
type RangeIter struct {
	db      *DB
	table   int
	lo, hi  int64
	cols    int
	rb      int
	buf     []byte
	i       int
	started bool
	done    bool
	seen    bool // a row was returned; prev is valid
	prev    int64
}

// NewRangeIter starts a range; nothing is fetched before the first pull.
func (db *DB) NewRangeIter(table int, lo, hi int64) *RangeIter {
	ti := &tables[table]
	return &RangeIter{db: db, table: table, lo: lo, hi: hi, cols: ti.cols, rb: ti.rowBytes}
}

// Next fills row and returns true, or returns false at the end.
func (it *RangeIter) Next(row *Row) (bool, error) {
	if it.done {
		return false, nil
	}
	if !it.started {
		it.started = true
		if it.lo > it.hi || it.db.hdr.t[it.table].root == 0 {
			it.done = true
			return false, nil
		}
		var path [MaxDepth]pathEntry
		_, leaf, err := it.db.descend(it.table, it.lo, &path)
		if err != nil {
			return false, err
		}
		it.buf = leaf.buf[:]
		it.i = lowerBound(it.buf, it.rb, it.lo)
	}
	for it.i == pgCount(it.buf) {
		next := leafNext(it.buf)
		if next == 0 {
			it.done = true
			return false, nil
		}
		fr, err := it.db.fetch(next, it.table, kindLeaf)
		if err != nil {
			return false, err
		}
		it.buf = fr.buf[:]
		it.i = 0
	}
	k := leafKey(it.buf, it.rb, it.i)
	// Guard against cyclic chains in corrupt files; never fires on a valid
	// tree, whose ids strictly increase along the chain.
	if it.seen && k <= it.prev {
		return false, fail(2, "format: ids not increasing")
	}
	if k > it.hi {
		it.done = true
		return false, nil
	}
	it.seen, it.prev = true, k
	getRow(it.buf[pageBody+it.i*it.rb:], row, it.cols)
	it.i++
	it.db.Stats.RowsVisited++
	return true, nil
}

// Scan is a full scan of a table's leaf chain (section 5), validating the
// chain as in section 9.
type Scan struct {
	db       *DB
	table    int
	cols, rb int
	buf      []byte
	pos, n   int
	next     uint64
	started  bool
	seen     []uint64 // bitset of visited leaf pages
	havePrev bool
	prev     int64
	total    uint64
}

// NewScan starts a full scan of table.
func (db *DB) NewScan(table int) *Scan {
	ti := &tables[table]
	return &Scan{db: db, table: table, cols: ti.cols, rb: ti.rowBytes, next: db.hdr.t[table].first,
		seen: make([]uint64, (db.hdr.pageCount+63)/64)}
}

// Next fills row and returns true, or returns false at the end.
func (s *Scan) Next(row *Row) (bool, error) {
	for s.pos == s.n {
		p := s.next
		if p == 0 {
			if s.total != s.db.hdr.t[s.table].rows {
				return false, fail(2, "format: row count mismatch")
			}
			return false, nil
		}
		if s.seen[p/64]&(1<<(p%64)) != 0 {
			return false, fail(2, "format: leaf chain cycle")
		}
		s.seen[p/64] |= 1 << (p % 64)
		fr, err := s.db.fetch(p, s.table, kindLeaf)
		if err != nil {
			return false, err
		}
		s.buf = fr.buf[:]
		s.pos, s.n = 0, pgCount(s.buf)
		s.next = leafNext(s.buf)
	}
	getRow(s.buf[pageBody+s.pos*s.rb:], row, s.cols)
	if s.havePrev && row[ColID] <= s.prev {
		return false, fail(2, "format: ids not increasing")
	}
	s.havePrev, s.prev = true, row[ColID]
	s.pos++
	s.total++
	s.db.Stats.RowsVisited++
	return true, nil
}
