package sqlb

import (
	"bufio"
	"bytes"
	"time"
)

// Traces (spec/m4.md section 2): a batch of lookups, ranges and scripts run
// in one session, with the output hashed instead of printed.

const (
	fnvOffset = 0xcbf29ce484222325
	fnvPrime  = 0x100000001b3
)

// digest is an io.Writer that feeds every byte to 64-bit FNV-1a and counts
// output lines.
type digest struct {
	h    uint64
	rows int64
}

func (d *digest) Write(p []byte) (int, error) {
	h := d.h
	for _, b := range p {
		h = (h ^ uint64(b)) * fnvPrime
		if b == '\n' {
			d.rows++
		}
	}
	d.h = h
	return len(p), nil
}

// TraceResult is the outcome of a successful trace.
type TraceResult struct {
	Digest  uint64
	Rows    int64
	Ops     int
	BatchNS int64
}

func badOp(line int) error { return fail(2, "trace at line %d: bad op", line) }

// TraceOps returns the number of operations in a trace file, or the error
// for a non-empty file that does not end in LF.
func TraceOps(data []byte) (int, error) {
	if len(data) > 0 && data[len(data)-1] != '\n' {
		return 0, badOp(1)
	}
	return bytes.Count(data, []byte{'\n'}), nil
}

// traceTable parses a table name field ending at the next space.
func traceTable(d []byte, pos *int) (int, bool) {
	i := bytes.IndexByte(d[*pos:], ' ')
	if i < 0 {
		return 0, false
	}
	t, ok := TableID(string(d[*pos : *pos+i]))
	*pos += i + 1
	return t, ok
}

// op runs one trace line (including its LF) through the engine.
func (e *Engine) op(line []byte) error {
	if len(line) >= 2 && line[0] == 'Q' && line[1] == ' ' {
		stmts, err := ParseScript(string(line[2 : len(line)-1]))
		if err != nil {
			return err
		}
		for _, s := range stmts {
			if err := e.Run(s); err != nil {
				return err
			}
		}
		return nil
	}
	if len(line) < 2 || (line[0] != 'L' && line[0] != 'R') || line[1] != ' ' {
		return errBadOp
	}
	pos := 2
	table, ok := traceTable(line, &pos)
	if !ok {
		return errBadOp
	}
	a := access{table: table, kind: accLookup}
	if line[0] == 'L' {
		a.lo, ok = parseField(line, &pos, '\n')
	} else {
		a.kind = accRange
		a.lo, ok = parseField(line, &pos, ' ')
		if ok {
			a.hi, ok = parseField(line, &pos, '\n')
		}
	}
	if !ok {
		return errBadOp
	}
	it := e.open(e.txn, &a)
	cols := Columns(table)
	var row Row
	for {
		ok, err := it.Next(&row)
		if !ok || err != nil {
			return err
		}
		for c := 0; c < cols; c++ {
			if c > 0 {
				e.out.WriteByte(',')
			}
			e.i64(row[c])
		}
		e.out.WriteByte('\n')
	}
}

// errBadOp marks a malformed L or R line; RunTrace adds the line number.
var errBadOp = &Error{Code: 2, Msg: "bad op"}

// RunTrace runs every operation of data (validated by TraceOps) against
// db in one session. If lat is non-nil it must have one slot per
// operation and receives each operation's duration in nanoseconds. An open
// transaction at the end is discarded.
func RunTrace(db *DB, data []byte, lat []int64) (TraceResult, error) {
	d := &digest{h: fnvOffset}
	w := bufio.NewWriterSize(d, 65536)
	e := NewEngine(db, w)
	n := 0
	start := time.Now()
	prev := start
	for len(data) > 0 {
		i := bytes.IndexByte(data, '\n')
		line := data[:i+1]
		data = data[i+1:]
		n++
		if err := e.op(line); err != nil {
			if err == errBadOp {
				return TraceResult{}, badOp(n)
			}
			if te, ok := err.(*Error); ok && te.Code == 1 {
				return TraceResult{}, fail(1, "trace at line %d: %s", n, te.Msg)
			}
			return TraceResult{}, err
		}
		w.Flush()
		if lat != nil {
			now := time.Now()
			lat[n-1] = int64(now.Sub(prev))
			prev = now
		}
	}
	end := prev // with lat, the last operation's clock read ends the batch
	if lat == nil {
		end = time.Now()
	}
	return TraceResult{Digest: d.h, Rows: d.rows, Ops: n, BatchNS: int64(end.Sub(start))}, nil
}
