package sqlb

import (
	"bytes"
	"encoding/binary"
)

// File format version 2 (spec/format.md).
const (
	PageSize    = 4096
	Version     = 2
	CacheFrames = 4096
	IC          = 253 // internal node key capacity
	MaxDepth    = 16

	kindLeaf     = 1
	kindInternal = 2

	pageBody = 32 // leaf rows and internal child 0 start here

	TableCustomers = 0
	TableOrders    = 1

	// NumCols is the column count of the SQL-queryable table (orders).
	NumCols = 5
)

const (
	ColID = iota
	ColCustomerID
	ColDay
	ColAmountCents
	ColStatus
)

// Row holds up to five i64 columns in spec order (customers use two).
type Row [NumCols]int64

type tableInfo struct {
	name     string
	cols     int
	rowBytes int
	lc       int // leaf capacity
}

var tables = [2]tableInfo{
	{"customers", 2, 16, 254},
	{"orders", 5, 40, 101},
}

// TableID maps an exact lowercase table name to its id.
func TableID(name string) (int, bool) {
	for i := range tables {
		if tables[i].name == name {
			return i, true
		}
	}
	return 0, false
}

var magic = []byte("SQLBENCH")

var le = binary.LittleEndian

type tableDesc struct {
	root, rows, first uint64
	depth             uint32
}

type header struct {
	pageCount uint64
	t         [2]tableDesc
}

func (h *header) encode(b []byte) {
	clear(b[:PageSize])
	copy(b, magic)
	le.PutUint32(b[8:], Version)
	le.PutUint32(b[12:], PageSize)
	le.PutUint64(b[16:], h.pageCount)
	le.PutUint32(b[24:], 2)
	for i := range h.t {
		d := b[32+32*i:]
		le.PutUint64(d[0:], h.t[i].root)
		le.PutUint64(d[8:], h.t[i].rows)
		le.PutUint32(d[16:], uint32(tables[i].cols))
		le.PutUint32(d[20:], h.t[i].depth)
		le.PutUint64(d[24:], h.t[i].first)
	}
}

// decodeHeader validates page 0 against the file size (format.md section 9).
func decodeHeader(b []byte, fileSize int64) (header, error) {
	var h header
	if !bytes.Equal(b[:8], magic) {
		return h, fail(2, "format: bad magic")
	}
	if le.Uint32(b[8:]) != Version {
		return h, fail(2, "format: unsupported version")
	}
	if le.Uint32(b[12:]) != PageSize || le.Uint32(b[24:]) != 2 {
		return h, fail(2, "format: bad page size or table count")
	}
	pc := le.Uint64(b[16:])
	if pc == 0 || pc > uint64(fileSize)/PageSize || uint64(fileSize) != pc*PageSize {
		return h, fail(2, "format: file size does not match page count")
	}
	h.pageCount = pc
	for i := range h.t {
		d := b[32+32*i:]
		t := tableDesc{root: le.Uint64(d[0:]), rows: le.Uint64(d[8:]), depth: le.Uint32(d[20:]),
			first: le.Uint64(d[24:])}
		if le.Uint32(d[16:]) != uint32(tables[i].cols) {
			return h, fail(2, "format: bad column count")
		}
		if t.root == 0 {
			if t.rows != 0 || t.depth != 0 || t.first != 0 {
				return h, fail(2, "format: bad empty table descriptor")
			}
		} else if t.root >= pc || t.first == 0 || t.first >= pc || t.depth < 1 || t.depth > MaxDepth {
			return h, fail(2, "format: bad table descriptor")
		}
		h.t[i] = t
	}
	return h, nil
}

// Page field accessors. Fields are decoded from the frame bytes on access.

func pgKind(b []byte) uint32   { return le.Uint32(b[0:]) }
func pgTable(b []byte) uint32  { return le.Uint32(b[4:]) }
func pgCount(b []byte) int     { return int(le.Uint32(b[8:])) }
func setCount(b []byte, n int) { le.PutUint32(b[8:], uint32(n)) }

func leafNext(b []byte) uint64       { return le.Uint64(b[16:]) }
func setLeafNext(b []byte, p uint64) { le.PutUint64(b[16:], p) }
func leafKey(b []byte, rb, i int) int64 {
	return int64(le.Uint64(b[pageBody+i*rb:]))
}

// Internal pages: child i at 32 + 16 i, key i at 40 + 16 i.
func intKey(b []byte, i int) int64    { return int64(le.Uint64(b[40+16*i:])) }
func intChild(b []byte, i int) uint64 { return le.Uint64(b[pageBody+16*i:]) }
func initPage(b []byte, kind, table int) {
	le.PutUint32(b[0:], uint32(kind))
	le.PutUint32(b[4:], uint32(table))
}

func putRow(dst []byte, row *Row, cols int) {
	for c := 0; c < cols; c++ {
		le.PutUint64(dst[8*c:], uint64(row[c]))
	}
}

func getRow(src []byte, row *Row, cols int) {
	for c := 0; c < cols; c++ {
		row[c] = int64(le.Uint64(src[8*c:]))
	}
}

// validatePage applies the per-page checks done when a page is read
// (format.md section 9, refdb.decode): table id, count range, pointer
// ranges and strictly increasing keys.
func validatePage(b []byte, pageCount uint64) error {
	table := pgTable(b)
	if table > 1 {
		return fail(2, "format: bad table id")
	}
	n := pgCount(b)
	switch pgKind(b) {
	case kindLeaf:
		ti := &tables[table]
		if n < 1 || n > ti.lc {
			return fail(2, "format: bad leaf row count")
		}
		if leafNext(b) >= pageCount {
			return fail(2, "format: bad next pointer")
		}
		for i := 1; i < n; i++ {
			if leafKey(b, ti.rowBytes, i) <= leafKey(b, ti.rowBytes, i-1) {
				return fail(2, "format: keys out of order")
			}
		}
	case kindInternal:
		if n < 1 || n > IC {
			return fail(2, "format: bad key count")
		}
		for i := 0; i <= n; i++ {
			if c := intChild(b, i); c == 0 || c >= pageCount {
				return fail(2, "format: bad child pointer")
			}
		}
		for i := 1; i < n; i++ {
			if intKey(b, i) <= intKey(b, i-1) {
				return fail(2, "format: keys out of order")
			}
		}
	default:
		return fail(2, "format: bad page kind")
	}
	return nil
}

// Columns is the column count of a table.
func Columns(table int) int { return tables[table].cols }

// DecodeRow decodes one row of cols columns from its page bytes.
func DecodeRow(src []byte, row *Row, cols int) { getRow(src, row, cols) }
