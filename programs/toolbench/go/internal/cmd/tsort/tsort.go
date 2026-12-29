// Package tsort implements tsort [FILE] (spec/full.md).
package tsort

import (
	"toolb/internal/lib/diag"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func isSpace(c byte) bool {
	return c == ' ' || c == '\t' || c == '\n' || c == '\v' || c == '\f' || c == '\r'
}

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	op, ok := opts.Single(p.Operands())
	if !ok {
		return 2
	}
	data, err := stream.ReadFile(op)
	if err != nil {
		diag.FileError(op, err)
		return 2
	}
	var tokens []string
	for i := 0; i < len(data); {
		for i < len(data) && isSpace(data[i]) {
			i++
		}
		j := i
		for j < len(data) && !isSpace(data[j]) {
			j++
		}
		if j > i {
			tokens = append(tokens, string(data[i:j]))
		}
		i = j
	}
	if len(tokens)%2 != 0 {
		return diag.DataError(op)
	}
	index := map[string]int{}
	var names []string
	id := func(s string) int {
		k, ok := index[s]
		if !ok {
			k = len(names)
			index[s] = k
			names = append(names, s)
		}
		return k
	}
	var succ [][]int
	var preds []int // unprinted predecessors
	for k := 0; k < len(tokens); k += 2 {
		a, b := id(tokens[k]), id(tokens[k+1])
		for len(succ) < len(names) {
			succ = append(succ, nil)
			preds = append(preds, 0)
		}
		if a != b {
			succ[a] = append(succ[a], b)
			preds[b]++
		}
	}
	printed := make([]bool, len(names))
	status := 0
	for left := len(names); left > 0; left-- {
		next := -1
		for k := range names {
			if !printed[k] && preds[k] == 0 {
				next = k
				break
			}
		}
		if next < 0 {
			diag.Print(op + ": input contains a loop")
			status = 1
			for k := range names {
				if !printed[k] {
					next = k
					break
				}
			}
		}
		printed[next] = true
		for _, s := range succ[next] {
			preds[s]--
		}
		stream.WriteString(names[next] + "\n")
	}
	return status
}
