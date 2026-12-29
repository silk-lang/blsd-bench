// Package diff implements diff [-u] FILE1 FILE2 (spec/standard.md): an LCS
// edit script with a fixed traceback, printed in normal or unified form.
package diff

import (
	"strconv"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

const maxCells = 25_000_000

// edit is one step of the script: kind '=' (keep), '-' or '+', with the
// FILE1 index i and FILE2 index j at that step.
type edit struct {
	kind byte
	i, j int
}

// splitLines splits data into lines that keep their LF.
func splitLines(data []byte) [][]byte {
	var out [][]byte
	start := 0
	for k, c := range data {
		if c == '\n' {
			out = append(out, data[start:k+1])
			start = k + 1
		}
	}
	if start < len(data) {
		out = append(out, data[start:])
	}
	return out
}

// script computes the edit script of a and b (spec/standard.md diff), or
// false if the middle part exceeds maxCells.
func script(a, b []int32) ([]edit, bool) {
	n, m := len(a), len(b)
	p := 0
	for p < n && p < m && a[p] == b[p] {
		p++
	}
	s := 0
	for s < n-p && s < m-p && a[n-1-s] == b[m-1-s] {
		s++
	}
	A, B := a[p:n-s], b[p:m-s]
	na, nb := len(A), len(B)
	if int64(na)*int64(nb) > maxCells {
		return nil, false
	}
	ops := make([]edit, 0, n+m)
	for k := 0; k < p; k++ {
		ops = append(ops, edit{'=', k, k})
	}
	// L[i*(nb+1)+j] is the LCS length of A[i:] and B[j:].
	w := nb + 1
	L := make([]int32, (na+1)*w)
	for i := na - 1; i >= 0; i-- {
		row, next := L[i*w:(i+1)*w], L[(i+1)*w:(i+2)*w]
		ai := A[i]
		for j := nb - 1; j >= 0; j-- {
			if ai == B[j] {
				row[j] = next[j+1] + 1
			} else {
				row[j] = max(next[j], row[j+1])
			}
		}
	}
	i, j := 0, 0
	for i < na && j < nb {
		switch {
		case A[i] == B[j]:
			ops = append(ops, edit{'=', p + i, p + j})
			i++
			j++
		case L[(i+1)*w+j] >= L[i*w+j+1]:
			ops = append(ops, edit{'-', p + i, p + j})
			i++
		default:
			ops = append(ops, edit{'+', p + i, p + j})
			j++
		}
	}
	for ; i < na; i++ {
		ops = append(ops, edit{'-', p + i, p + j})
	}
	for ; j < nb; j++ {
		ops = append(ops, edit{'+', p + i, p + j})
	}
	for k := 0; k < s; k++ {
		ops = append(ops, edit{'=', n - s + k, m - s + k})
	}
	return ops, true
}

// block is the index range [k0, k1) of a maximal run of non-keep edits.
type block struct{ k0, k1 int }

func blocksOf(ops []edit) []block {
	var out []block
	for k := 0; k < len(ops); {
		if ops[k].kind == '=' {
			k++
			continue
		}
		k0 := k
		for k < len(ops) && ops[k].kind != '=' {
			k++
		}
		out = append(out, block{k0, k})
	}
	return out
}

func putLine(mark string, line []byte) {
	stream.WriteString(mark)
	stream.Write(line)
	if len(line) == 0 || line[len(line)-1] != '\n' {
		stream.WriteString("\n\\ No newline at end of file\n")
	}
}

func itoa(v int) string { return strconv.Itoa(v) }

func rng(first, last int) string {
	if first == last {
		return itoa(first)
	}
	return itoa(first) + "," + itoa(last)
}

func Main(args []string) int {
	unified := false
	p := opts.New(args, "u")
	for p.Next() {
		unified = true
	}
	if p.Failed() {
		return 2
	}
	names := p.Operands()
	if len(names) < 2 {
		return diag.MissingOperand()
	}
	if len(names) > 2 {
		return diag.ExtraOperand(names[2])
	}
	var files [2][][]byte
	for k, op := range names {
		data, err := stream.ReadFile(op)
		if err != nil {
			diag.FileError(op, err)
			return 2
		}
		files[k] = splitLines(data)
	}
	// Compare lines by id: equal lines (terminator included) share one.
	ids := map[string]int32{}
	var seqs [2][]int32
	for k, ls := range files {
		for _, l := range ls {
			id, ok := ids[string(l)]
			if !ok {
				id = int32(len(ids))
				ids[string(l)] = id
			}
			seqs[k] = append(seqs[k], id)
		}
	}
	ops, ok := script(seqs[0], seqs[1])
	if !ok {
		diag.Print("input too large")
		return 2
	}
	blocks := blocksOf(ops)
	if len(blocks) == 0 {
		return 0
	}
	a, b := files[0], files[1]
	if unified {
		printUnified(names, a, b, ops, blocks)
	} else {
		printNormal(a, b, ops, blocks)
	}
	return 1
}

func printNormal(a, b [][]byte, ops []edit, blocks []block) {
	for _, blk := range blocks {
		var dels, ins []int
		for _, e := range ops[blk.k0:blk.k1] {
			if e.kind == '-' {
				dels = append(dels, e.i)
			} else {
				ins = append(ins, e.j)
			}
		}
		first := ops[blk.k0]
		var head string
		switch {
		case len(dels) > 0 && len(ins) > 0:
			head = rng(dels[0]+1, dels[len(dels)-1]+1) + "c" + rng(ins[0]+1, ins[len(ins)-1]+1)
		case len(dels) > 0:
			head = rng(dels[0]+1, dels[len(dels)-1]+1) + "d" + itoa(first.j)
		default:
			head = itoa(first.i) + "a" + rng(ins[0]+1, ins[len(ins)-1]+1)
		}
		stream.WriteString(head + "\n")
		for _, x := range dels {
			putLine("< ", a[x])
		}
		if len(dels) > 0 && len(ins) > 0 {
			stream.WriteString("---\n")
		}
		for _, y := range ins {
			putLine("> ", b[y])
		}
	}
}

func printUnified(names []string, a, b [][]byte, ops []edit, blocks []block) {
	stream.WriteString("--- " + names[0] + "\n+++ " + names[1] + "\n")
	// Blocks at most 6 kept lines apart share a hunk.
	var hunks [][]block
	for _, blk := range blocks {
		if n := len(hunks); n > 0 && blk.k0-hunks[n-1][len(hunks[n-1])-1].k1 <= 6 {
			hunks[n-1] = append(hunks[n-1], blk)
		} else {
			hunks = append(hunks, []block{blk})
		}
	}
	for _, h := range hunks {
		h0 := max(0, h[0].k0-3)
		h1 := min(len(ops), h[len(h)-1].k1+3)
		c1, c2 := 0, 0
		for _, e := range ops[h0:h1] {
			if e.kind != '+' {
				c1++
			}
			if e.kind != '-' {
				c2++
			}
		}
		side := func(start, count int) string {
			if count > 0 {
				start++
			}
			if count == 1 {
				return itoa(start)
			}
			return itoa(start) + "," + itoa(count)
		}
		stream.WriteString("@@ -" + side(ops[h0].i, c1) + " +" + side(ops[h0].j, c2) + " @@\n")
		for k := h0; k < h1; {
			if ops[k].kind == '=' {
				putLine(" ", a[ops[k].i])
				k++
				continue
			}
			e := k
			for e < h1 && ops[e].kind != '=' {
				e++
			}
			for _, op := range ops[k:e] {
				if op.kind == '-' {
					putLine("-", a[op.i])
				}
			}
			for _, op := range ops[k:e] {
				if op.kind == '+' {
					putLine("+", b[op.j])
				}
			}
			k = e
		}
	}
}
