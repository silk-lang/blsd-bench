package sqlb

import (
	"errors"
	"fmt"
	"io"
	"os"
	"slices"
)

// Stats are the diagnostic counters of format.md section 8.
type Stats struct {
	PageReads, CacheHits, PageWrites, PageAllocs uint64
	LeafSplits, InternalSplits, RootSplits       uint64
	RowsVisited                                  uint64
}

// Line formats the counters as the `--stats` line (without LF).
func (s *Stats) Line() string {
	return fmt.Sprintf("stats page_reads=%d cache_hits=%d page_writes=%d page_allocs=%d leaf_splits=%d "+
		"internal_splits=%d root_splits=%d rows_visited=%d", s.PageReads, s.CacheHits, s.PageWrites,
		s.PageAllocs, s.LeafSplits, s.InternalSplits, s.RootSplits, s.RowsVisited)
}

// frame is one cache slot. Frames form an intrusive doubly linked recency
// list; the page bytes live in the frame and fields are decoded on access.
type frame struct {
	page       uint64
	dirty      bool
	prev, next *frame
	buf        [PageSize]byte
}

// DB is an open database: the file, the in-memory header page, the LRU page
// cache (format.md section 7) and the counters.
type DB struct {
	f      *os.File
	path   string
	hdr    header
	frames map[uint64]*frame
	lru    frame // sentinel: lru.next is most recently used, lru.prev least
	Stats  Stats

	scratch []byte // split staging area
}

func newDB(f *os.File, path string) *DB {
	db := &DB{f: f, path: path, frames: make(map[uint64]*frame)}
	db.lru.next, db.lru.prev = &db.lru, &db.lru
	db.hdr.pageCount = 1
	return db
}

// Create creates or truncates path and starts from an empty in-memory
// header (no header read).
func Create(path string) (*DB, error) {
	f, err := os.OpenFile(path, os.O_RDWR|os.O_CREATE|os.O_TRUNC, 0o644)
	if err != nil {
		return nil, fail(2, "io: cannot create %s", path)
	}
	return newDB(f, path), nil
}

// Open opens an existing database and validates its header page.
func Open(path string, write bool) (*DB, error) {
	flag := os.O_RDONLY
	if write {
		flag = os.O_RDWR
	}
	f, err := os.OpenFile(path, flag, 0)
	if err != nil {
		return nil, fail(2, "io: cannot open %s", path)
	}
	db := newDB(f, path)
	b := make([]byte, PageSize)
	n, err := f.ReadAt(b, 0)
	db.Stats.PageReads++
	if n < PageSize {
		f.Close()
		if err != nil && !errors.Is(err, io.EOF) {
			return nil, fail(2, "io: cannot read %s", path)
		}
		return nil, fail(2, "format: truncated header page")
	}
	st, err := f.Stat()
	if err != nil {
		f.Close()
		return nil, fail(2, "io: cannot stat %s", path)
	}
	db.hdr, err = decodeHeader(b, st.Size())
	if err != nil {
		f.Close()
		return nil, err
	}
	return db, nil
}

// PageCount is the in-memory page count.
func (db *DB) PageCount() uint64 { return db.hdr.pageCount }

// RowCount is the header row count of a table.
func (db *DB) RowCount(table int) uint64 { return db.hdr.t[table].rows }

func (db *DB) unlink(fr *frame) {
	fr.prev.next = fr.next
	fr.next.prev = fr.prev
}

func (db *DB) pushFront(fr *frame) {
	fr.prev = &db.lru
	fr.next = db.lru.next
	db.lru.next.prev = fr
	db.lru.next = fr
}

func (db *DB) writePage(p uint64, b []byte) error {
	if _, err := db.f.WriteAt(b[:PageSize], int64(p)*PageSize); err != nil {
		return fail(2, "io: cannot write %s", db.path)
	}
	db.Stats.PageWrites++
	return nil
}

// takeFrame returns a free frame: a new one while fewer than CacheFrames
// exist (frames are allocated lazily), otherwise the evicted least
// recently used frame (section 7.5), written first if dirty. Pages on the
// current descent path were all fetched or allocated during the current
// operation, so with 4096 frames they are never the least recently used.
func (db *DB) takeFrame() (*frame, error) {
	if len(db.frames) < CacheFrames {
		return new(frame), nil
	}
	v := db.lru.prev
	db.unlink(v)
	delete(db.frames, v.page)
	if v.dirty {
		if err := db.writePage(v.page, v.buf[:]); err != nil {
			return nil, err
		}
	}
	return v, nil
}

// fetch returns page p, which must be of the given kind and table
// (section 7.2). A page read from the file is validated once.
func (db *DB) fetch(p uint64, table int, kind uint32) (*frame, error) {
	fr, ok := db.frames[p]
	if ok {
		db.Stats.CacheHits++
		db.unlink(fr)
		db.pushFront(fr)
	} else {
		var err error
		fr, err = db.takeFrame()
		if err != nil {
			return nil, err
		}
		n, err := db.f.ReadAt(fr.buf[:], int64(p)*PageSize)
		if n < PageSize {
			if err != nil && !errors.Is(err, io.EOF) {
				return nil, fail(2, "io: cannot read %s", db.path)
			}
			return nil, fail(2, "format: truncated page")
		}
		db.Stats.PageReads++
		if err := validatePage(fr.buf[:], db.hdr.pageCount); err != nil {
			return nil, err
		}
		fr.page, fr.dirty = p, false
		db.frames[p] = fr
		db.pushFront(fr)
	}
	if pgKind(fr.buf[:]) != kind || pgTable(fr.buf[:]) != uint32(table) {
		return nil, fail(2, "format: unexpected page kind or table")
	}
	return fr, nil
}

// allocate appends a zeroed, dirty, most recently used page (section 7.3).
func (db *DB) allocate() (*frame, error) {
	fr, err := db.takeFrame()
	if err != nil {
		return nil, err
	}
	clear(fr.buf[:])
	fr.page, fr.dirty = db.hdr.pageCount, true
	db.hdr.pageCount++
	db.frames[fr.page] = fr
	db.pushFront(fr)
	db.Stats.PageAllocs++
	return fr, nil
}

// Flush writes every dirty frame in ascending page order, then the header
// page (section 7.4).
func (db *DB) Flush() error {
	dirty := make([]*frame, 0, len(db.frames))
	for _, fr := range db.frames {
		if fr.dirty {
			dirty = append(dirty, fr)
		}
	}
	slices.SortFunc(dirty, func(a, b *frame) int {
		if a.page < b.page {
			return -1
		}
		if a.page > b.page {
			return 1
		}
		return 0
	})
	for _, fr := range dirty {
		if err := db.writePage(fr.page, fr.buf[:]); err != nil {
			return err
		}
		fr.dirty = false
	}
	b := make([]byte, PageSize)
	db.hdr.encode(b)
	return db.writePage(0, b)
}

// Close releases the file without writing anything.
func (db *DB) Close() error {
	if err := db.f.Close(); err != nil {
		return fail(2, "io: cannot close %s", db.path)
	}
	return nil
}
