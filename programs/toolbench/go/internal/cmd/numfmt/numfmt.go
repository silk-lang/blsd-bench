// Package numfmt implements numfmt [-f UNIT] [-t UNIT] [NUMBER]...
// (spec/full.md). Values are exact: integers scaled by 10^9.
package numfmt

import (
	"math/big"
	"strings"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/lines"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

// unit is a suffix system; base 0 is "none".
type unit struct {
	base     int64
	suffixes []string // for powers 1..6
}

var units = map[string]unit{
	"none":  {},
	"si":    {1000, []string{"K", "M", "G", "T", "P", "E"}},
	"iec":   {1024, []string{"K", "M", "G", "T", "P", "E"}},
	"iec-i": {1024, []string{"Ki", "Mi", "Gi", "Ti", "Pi", "Ei"}},
}

var scale = big.NewInt(1_000_000_000)

func isDigits(s string, lo, hi int) bool {
	if len(s) < lo || len(s) > hi {
		return false
	}
	for i := 0; i < len(s); i++ {
		if s[i] < '0' || s[i] > '9' {
			return false
		}
	}
	return true
}

// parse returns |value| * 10^9 and the sign.
func parse(s string, from unit) (*big.Int, bool, bool) {
	neg := strings.HasPrefix(s, "-")
	if neg {
		s = s[1:]
	}
	mult := big.NewInt(1)
	if from.base != 0 {
		for p := len(from.suffixes) - 1; p >= 0; p-- {
			if sfx := from.suffixes[p]; strings.HasSuffix(s, sfx) {
				s = s[:len(s)-len(sfx)]
				mult.Exp(big.NewInt(from.base), big.NewInt(int64(p+1)), nil)
				break
			}
		}
	}
	whole, frac, dot := strings.Cut(s, ".")
	if !isDigits(whole, 1, 18) || dot && !isDigits(frac, 1, 9) {
		return nil, false, false
	}
	v, _ := new(big.Int).SetString(whole+frac+strings.Repeat("0", 9-len(frac)), 10)
	return v.Mul(v, mult), neg, true
}

// ceilDiv returns ceil(a / b) for non-negative a and positive b.
func ceilDiv(a, b *big.Int) *big.Int {
	q, r := new(big.Int).QuoRem(a, b, new(big.Int))
	if r.Sign() != 0 {
		q.Add(q, big.NewInt(1))
	}
	return q
}

func format(x *big.Int, to unit) string {
	if to.base == 0 {
		return ceilDiv(x, scale).String()
	}
	b := big.NewInt(to.base)
	powers := []*big.Int{new(big.Int).Set(scale)} // B^p * 10^9
	for p := 1; p <= 6; p++ {
		powers = append(powers, new(big.Int).Mul(powers[p-1], b))
	}
	if x.Cmp(powers[1]) < 0 {
		return ceilDiv(x, scale).String()
	}
	p := 1
	for p < 6 && x.Cmp(powers[p+1]) >= 0 {
		p++
	}
	for {
		// q = x / B^p; tenths = ceil(10 q).
		tenths := ceilDiv(new(big.Int).Mul(x, big.NewInt(10)), powers[p])
		if tenths.Cmp(big.NewInt(100)) < 0 {
			t := tenths.Int64()
			return string(rune('0'+t/10)) + "." + string(rune('0'+t%10)) + to.suffixes[p-1]
		}
		if x.Cmp(new(big.Int).Mul(powers[p], big.NewInt(10))) < 0 {
			return "10" + to.suffixes[p-1] // q < 10 rounded up to 10
		}
		whole := ceilDiv(x, powers[p])
		if whole.Cmp(b) < 0 || p == 6 {
			return whole.String() + to.suffixes[p-1]
		}
		p++
	}
}

func Main(args []string) int {
	names := [2]string{"none", "none"}
	p := opts.New(args, "f:t:")
	for p.Next() {
		if p.Letter == 'f' {
			names[0] = p.Arg
		} else {
			names[1] = p.Arg
		}
	}
	if p.Failed() {
		return 2
	}
	var sel [2]unit
	for k, name := range names {
		u, ok := units[name]
		if !ok {
			return diag.InvalidArgument(name)
		}
		sel[k] = u
	}
	from, to := sel[0], sel[1]
	nums := p.Operands()
	if len(nums) == 0 {
		data, err := stream.ReadFile("-")
		if err != nil {
			diag.FileError("-", err)
			return 2
		}
		for _, l := range lines.Contents(data) {
			nums = append(nums, string(l))
		}
	}
	for _, s := range nums {
		x, neg, ok := parse(s, from)
		if !ok {
			return diag.InvalidNumber(s)
		}
		out := format(x, to)
		if neg && x.Sign() != 0 {
			out = "-" + out
		}
		stream.WriteString(out + "\n")
	}
	return 0
}
