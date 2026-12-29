// Package factor implements factor [NUMBER]... (spec/full.md): Pollard's
// rho with a deterministic Miller–Rabin test for 64-bit values.
package factor

import (
	"math/bits"
	"slices"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

func mulmod(a, b, m uint64) uint64 {
	hi, lo := bits.Mul64(a, b)
	_, r := bits.Div64(hi%m, lo, m)
	return r
}

func powmod(a, e, m uint64) uint64 {
	r := uint64(1)
	for a %= m; e > 0; e >>= 1 {
		if e&1 == 1 {
			r = mulmod(r, a, m)
		}
		a = mulmod(a, a, m)
	}
	return r
}

// isPrime is exact for every 64-bit n with these witnesses.
func isPrime(n uint64) bool {
	if n < 2 {
		return false
	}
	for _, p := range []uint64{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37} {
		if n%p == 0 {
			return n == p
		}
	}
	d, s := n-1, 0
	for d%2 == 0 {
		d /= 2
		s++
	}
	for _, a := range []uint64{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37} {
		x := powmod(a, d, n)
		if x == 1 || x == n-1 {
			continue
		}
		composite := true
		for r := 1; r < s; r++ {
			x = mulmod(x, x, n)
			if x == n-1 {
				composite = false
				break
			}
		}
		if composite {
			return false
		}
	}
	return true
}

func gcd(a, b uint64) uint64 {
	for b != 0 {
		a, b = b, a%b
	}
	return a
}

// rho returns a non-trivial factor of the odd composite n.
func rho(n uint64) uint64 {
	for c := uint64(1); ; c++ {
		f := func(x uint64) uint64 { return (mulmod(x, x, n) + c) % n }
		x, y, d := uint64(2), uint64(2), uint64(1)
		for d == 1 {
			x = f(x)
			y = f(f(y))
			if x > y {
				d = gcd(x-y, n)
			} else {
				d = gcd(y-x, n)
			}
		}
		if d != n {
			return d
		}
	}
}

func factors(n uint64, out []uint64) []uint64 {
	if n < 2 {
		return out
	}
	for _, p := range []uint64{2, 3, 5, 7, 11, 13, 17, 19, 23, 29, 31, 37} {
		for n%p == 0 {
			out = append(out, p)
			n /= p
		}
	}
	var split func(n uint64)
	split = func(n uint64) {
		if n == 1 {
			return
		}
		if isPrime(n) {
			out = append(out, n)
			return
		}
		d := rho(n)
		split(d)
		split(n / d)
	}
	split(n)
	slices.Sort(out)
	return out
}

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
	words := p.Operands()
	if len(words) == 0 {
		data, err := stream.ReadFile("-")
		if err != nil {
			diag.FileError("-", err)
			return 2
		}
		for i := 0; i < len(data); {
			for i < len(data) && isSpace(data[i]) {
				i++
			}
			j := i
			for j < len(data) && !isSpace(data[j]) {
				j++
			}
			if j > i {
				words = append(words, string(data[i:j]))
			}
			i = j
		}
	}
	status := 0
	var fs []uint64
	var line []byte
	for _, w := range words {
		n, ok := numconv.ParseCount(w)
		if !ok {
			diag.InvalidNumber(w)
			status = 2
			continue
		}
		line = append(numconv.AppendUint(line[:0], uint64(n)), ':')
		fs = factors(uint64(n), fs[:0])
		if n < 2 {
			fs = fs[:0]
		}
		for _, f := range fs {
			line = numconv.AppendUint(append(line, ' '), f)
		}
		stream.Write(append(line, '\n'))
	}
	return status
}
