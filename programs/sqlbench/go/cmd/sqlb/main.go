// Command sqlb is the thin CLI over package sqlb (spec/m2.md section 1).
package main

import (
	"bufio"
	"errors"
	"fmt"
	"os"
	"strconv"

	"sqlbench/db/go/sqlb"
)

const usage = "usage: sqlb [--stats] load DB CUSTOMERS_CSV ORDERS_CSV | append DB TABLE CSV | query DB SCRIPT | " +
	"get DB TABLE KEY | range DB TABLE LO HI | check DB | trace DB TRACE [LATFILE]"

func usageErr(msg string) error {
	return &sqlb.Error{Code: 2, Msg: "usage: " + msg}
}

func table(name string) (int, error) {
	t, ok := sqlb.TableID(name)
	if !ok {
		return 0, usageErr("unknown table " + strconv.Quote(name))
	}
	return t, nil
}

func key(s string) (int64, error) {
	k, ok := sqlb.ParseKey(s)
	if !ok {
		return 0, usageErr("malformed key " + strconv.Quote(s))
	}
	return k, nil
}

// closeWrite flushes a database opened for writing and closes it.
func closeWrite(db *sqlb.DB, err error) error {
	if err != nil {
		db.Close()
		return err
	}
	if err := db.Flush(); err != nil {
		db.Close()
		return err
	}
	return db.Close()
}

func writeRow(w *bufio.Writer, tmp []byte, cols int, row *sqlb.Row) []byte {
	for c := 0; c < cols; c++ {
		if c > 0 {
			w.WriteByte(',')
		}
		tmp = strconv.AppendInt(tmp[:0], row[c], 10)
		w.Write(tmp)
	}
	w.WriteByte('\n')
	return tmp
}

// query runs a script (spec/m3.md section 1): parse everything, open the
// database, then run the statements in order. An open transaction at the
// end or after an error is discarded; only commits write to the file.
func query(path, script string) (*sqlb.Stats, error) {
	stmts, err := sqlb.ParseScript(script)
	if err != nil {
		return nil, err
	}
	db, err := sqlb.Open(path, true)
	if err != nil {
		return nil, err
	}
	defer db.Close()
	w := bufio.NewWriterSize(os.Stdout, 65536)
	defer w.Flush()
	e := sqlb.NewEngine(db, w)
	for _, s := range stmts {
		if err := e.Run(s); err != nil {
			return nil, err
		}
	}
	return &db.Stats, nil
}

// trace runs a trace file (spec/m4.md section 2). The file is read and
// split before the database is opened; latencies are written after the
// batch.
func trace(path, tracePath, latPath string) (*sqlb.Stats, error) {
	data, err := os.ReadFile(tracePath)
	if err != nil {
		return nil, &sqlb.Error{Code: 2, Msg: "io: cannot read " + tracePath}
	}
	ops, err := sqlb.TraceOps(data)
	if err != nil {
		return nil, err
	}
	var lat []int64
	if latPath != "" {
		lat = make([]int64, ops)
	}
	db, err := sqlb.Open(path, true)
	if err != nil {
		return nil, err
	}
	defer db.Close()
	res, err := sqlb.RunTrace(db, data, lat)
	if err != nil {
		return nil, err
	}
	fmt.Printf("digest %016x rows %d ops %d\n", res.Digest, res.Rows, res.Ops)
	fmt.Fprintf(os.Stderr, "batch_ns %d\n", res.BatchNS)
	if lat != nil {
		var b []byte
		for _, v := range lat {
			b = strconv.AppendInt(b, v, 10)
			b = append(b, '\n')
		}
		if err := os.WriteFile(latPath, b, 0o644); err != nil {
			return nil, &sqlb.Error{Code: 2, Msg: "io: cannot write " + latPath}
		}
	}
	return &db.Stats, nil
}

func run(args []string) (*sqlb.Stats, error) {
	if len(args) == 0 {
		return nil, usageErr("missing command")
	}
	cmd, a := args[0], args[1:]
	switch {
	case cmd == "load" && len(a) == 3:
		db, err := sqlb.Create(a[0])
		if err != nil {
			return nil, err
		}
		err = db.InsertCSV(sqlb.TableCustomers, a[1])
		if err == nil {
			err = db.InsertCSV(sqlb.TableOrders, a[2])
		}
		return &db.Stats, closeWrite(db, err)
	case cmd == "append" && len(a) == 3:
		t, err := table(a[1])
		if err != nil {
			return nil, err
		}
		db, err := sqlb.Open(a[0], true)
		if err != nil {
			return nil, err
		}
		return &db.Stats, closeWrite(db, db.InsertCSV(t, a[2]))
	case cmd == "query" && len(a) == 2:
		return query(a[0], a[1])
	case cmd == "trace" && (len(a) == 2 || len(a) == 3):
		lat := ""
		if len(a) == 3 {
			lat = a[2]
		}
		return trace(a[0], a[1], lat)
	case cmd == "get" && len(a) == 3:
		t, err := table(a[1])
		if err != nil {
			return nil, err
		}
		k, err := key(a[2])
		if err != nil {
			return nil, err
		}
		db, err := sqlb.Open(a[0], false)
		if err != nil {
			return nil, err
		}
		defer db.Close()
		var row sqlb.Row
		found, err := db.Get(t, k, &row)
		if err != nil {
			return nil, err
		}
		if found {
			w := bufio.NewWriter(os.Stdout)
			writeRow(w, nil, sqlb.Columns(t), &row)
			w.Flush()
		}
		return &db.Stats, nil
	case cmd == "range" && len(a) == 4:
		t, err := table(a[1])
		if err != nil {
			return nil, err
		}
		lo, err := key(a[2])
		if err != nil {
			return nil, err
		}
		hi, err := key(a[3])
		if err != nil {
			return nil, err
		}
		db, err := sqlb.Open(a[0], false)
		if err != nil {
			return nil, err
		}
		defer db.Close()
		w := bufio.NewWriterSize(os.Stdout, 65536)
		defer w.Flush()
		cols := sqlb.Columns(t)
		var row sqlb.Row
		var tmp []byte
		it := db.NewRangeIter(t, lo, hi)
		for {
			ok, err := it.Next(&row)
			if err != nil {
				return &db.Stats, err
			}
			if !ok {
				return &db.Stats, nil
			}
			tmp = writeRow(w, tmp, cols, &row)
		}
	case cmd == "check" && len(a) == 1:
		line, err := sqlb.Check(a[0])
		if err != nil {
			return nil, err
		}
		fmt.Println(line)
		return nil, nil
	}
	return nil, usageErr(usage[len("usage: "):])
}

func main() {
	args := os.Args[1:]
	stats := len(args) > 0 && args[0] == "--stats"
	if stats {
		args = args[1:]
	}
	st, err := run(args)
	if err != nil {
		var e *sqlb.Error
		code := 2
		if errors.As(err, &e) {
			code = e.Code
		}
		fmt.Fprintf(os.Stderr, "error: %s\n", err)
		os.Exit(code)
	}
	if stats {
		if st == nil {
			st = &sqlb.Stats{}
		}
		fmt.Fprintln(os.Stderr, st.Line())
	}
}
