package sqlb

import (
	"errors"
	"fmt"
	"io"
)

type leafRef struct{ page, next uint64 }

type checker struct {
	db     *DB
	owner  []uint8 // 0: unclaimed, else table id + 1
	bufs   [MaxDepth + 1][]byte
	leaves []leafRef
	rows   uint64
}

type bound struct {
	set bool
	v   int64
}

// read reads page p directly, outside the cache (format.md section 8).
func (c *checker) read(p uint64, level int) ([]byte, error) {
	if c.bufs[level] == nil {
		c.bufs[level] = make([]byte, PageSize)
	}
	b := c.bufs[level]
	n, err := c.db.f.ReadAt(b, int64(p)*PageSize)
	if n < PageSize {
		if err != nil && !errors.Is(err, io.EOF) {
			return nil, fail(2, "io: cannot read %s", c.db.path)
		}
		return nil, fail(2, "format: truncated page")
	}
	c.db.Stats.PageReads++
	return b, nil
}

// walk validates the subtree at page p, whose keys must lie in [lo, hi).
func (c *checker) walk(table int, p uint64, level, depth int, lo, hi bound) error {
	if c.owner[p] != 0 {
		return fail(2, "format: page %d reachable more than once", p)
	}
	c.owner[p] = uint8(table + 1)
	b, err := c.read(p, level)
	if err != nil {
		return err
	}
	if err := validatePage(b, c.db.hdr.pageCount); err != nil {
		return err
	}
	want := uint32(kindInternal)
	if level == depth {
		want = kindLeaf
	}
	if pgKind(b) != want || pgTable(b) != uint32(table) {
		return fail(2, "format: unexpected page kind or table at page %d", p)
	}
	n := pgCount(b)
	var first, last int64
	if want == kindLeaf {
		rb := tables[table].rowBytes
		first, last = leafKey(b, rb, 0), leafKey(b, rb, n-1)
	} else {
		first, last = intKey(b, 0), intKey(b, n-1)
	}
	if (lo.set && first < lo.v) || (hi.set && last >= hi.v) {
		return fail(2, "format: key outside parent bounds at page %d", p)
	}
	if want == kindLeaf {
		c.leaves = append(c.leaves, leafRef{p, leafNext(b)})
		c.rows += uint64(n)
		return nil
	}
	// Each level has its own buffer, so b stays valid while recursing.
	for i := 0; i <= n; i++ {
		clo, chi := lo, hi
		if i > 0 {
			clo = bound{true, intKey(b, i-1)}
		}
		if i < n {
			chi = bound{true, intKey(b, i)}
		}
		if err := c.walk(table, intChild(b, i), level+1, depth, clo, chi); err != nil {
			return err
		}
	}
	return nil
}

// Check validates the whole file (format.md section 9) and returns the
// success line without LF.
func Check(path string) (string, error) {
	db, err := Open(path, false)
	if err != nil {
		return "", err
	}
	defer db.Close()
	pc := db.hdr.pageCount
	c := &checker{db: db, owner: make([]uint8, pc)}
	c.owner[0] = 0xff
	for t := range tables {
		d := db.hdr.t[t]
		if d.root == 0 {
			continue
		}
		c.leaves, c.rows = c.leaves[:0], 0
		if err := c.walk(t, d.root, 1, int(d.depth), bound{}, bound{}); err != nil {
			return "", err
		}
		p := d.first
		for _, l := range c.leaves {
			if p != l.page {
				return "", fail(2, "format: %s leaf chain does not match the tree", tables[t].name)
			}
			p = l.next
		}
		if p != 0 {
			return "", fail(2, "format: %s leaf chain does not end at the last leaf", tables[t].name)
		}
		if c.rows != d.rows {
			return "", fail(2, "format: %s row count mismatch", tables[t].name)
		}
	}
	for p := uint64(1); p < pc; p++ {
		if c.owner[p] == 0 {
			return "", fail(2, "format: page %d belongs to no tree", p)
		}
	}
	return fmt.Sprintf("ok customers=%d orders=%d pages=%d", db.hdr.t[0].rows, db.hdr.t[1].rows, pc), nil
}
