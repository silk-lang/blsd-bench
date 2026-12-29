package sqlb

import (
	"bytes"
	"math"
	"os"
)

var csvHeaders = [2]string{"id,region\n", "id,customer_id,day,amount_cents,status\n"}

// parseField parses -?[0-9]+ fitting in i64 starting at d[*pos], which must
// be followed by end. On success *pos moves past end.
func parseField(d []byte, pos *int, end byte) (int64, bool) {
	i := *pos
	neg := false
	if i < len(d) && d[i] == '-' {
		neg = true
		i++
	}
	limit := uint64(math.MaxInt64)
	if neg {
		limit++
	}
	var mag uint64
	digits := 0
	for i < len(d) && d[i] >= '0' && d[i] <= '9' {
		dig := uint64(d[i] - '0')
		if mag > (limit-dig)/10 {
			return 0, false
		}
		mag = mag*10 + dig
		digits++
		i++
	}
	if digits == 0 || i >= len(d) || d[i] != end {
		return 0, false
	}
	*pos = i + 1
	if neg {
		return int64(-mag), true
	}
	return int64(mag), true
}

// ParseKey parses a command-line key: -?[0-9]+ fitting in i64.
func ParseKey(s string) (int64, bool) {
	d := []byte(s + "\n")
	pos := 0
	v, ok := parseField(d, &pos, '\n')
	return v, ok && pos == len(d)
}

// InsertCSV inserts the rows of a CSV file into table in file order,
// checking each row as in spec/m2.md section 2.
func (db *DB) InsertCSV(table int, path string) error {
	d, err := os.ReadFile(path)
	if err != nil {
		return fail(2, "io: cannot read %s", path)
	}
	name := tables[table].name
	cols := tables[table].cols
	if !bytes.HasPrefix(d, []byte(csvHeaders[table])) {
		return fail(2, "csv %s at line 1: bad header", name)
	}
	pos := len(csvHeaders[table])
	line := 1
	var row Row
	for pos < len(d) {
		line++
		for c := 0; c < cols; c++ {
			end := byte(',')
			if c == cols-1 {
				end = '\n'
			}
			v, ok := parseField(d, &pos, end)
			if !ok {
				return fail(2, "csv %s at line %d: bad field", name, line)
			}
			row[c] = v
		}
		if row[ColID] < 1 {
			return fail(2, "csv %s at line %d: id must be positive", name, line)
		}
		if table == TableOrders {
			leaf, _, err := db.Lookup(TableCustomers, row[ColCustomerID])
			if err != nil {
				return err
			}
			if leaf == nil {
				return fail(2, "csv %s at line %d: unknown customer", name, line)
			}
		}
		if err := db.Insert(table, &row); err != nil {
			if err == ErrDuplicate {
				return fail(2, "csv %s at line %d: duplicate id", name, line)
			}
			return err
		}
	}
	return nil
}
