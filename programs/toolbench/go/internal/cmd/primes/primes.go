// Package primes implements primes START STOP (spec/full.md) with a
// segmented sieve.
package primes

import (
	"math/bits"

	"toolb/internal/lib/diag"
	"toolb/internal/lib/numconv"
	"toolb/internal/lib/opts"
	"toolb/internal/lib/stream"
)

const segment = 1 << 16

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

func isqrt(n uint64) uint64 {
	r := uint64(0)
	for b := uint64(1) << 31; b > 0; b >>= 1 {
		if c := r + b; c*c <= n {
			r = c
		}
	}
	return r
}

// smallPrimes returns the primes up to n.
func smallPrimes(n uint64) []uint64 {
	composite := make([]bool, n+1)
	var out []uint64
	for i := uint64(2); i <= n; i++ {
		if composite[i] {
			continue
		}
		out = append(out, i)
		for j := i * i; j <= n; j += i {
			composite[j] = true
		}
	}
	return out
}

func Main(args []string) int {
	p := opts.New(args, "")
	for p.Next() {
	}
	if p.Failed() {
		return 2
	}
	ops := p.Operands()
	if len(ops) < 2 {
		return diag.MissingOperand()
	}
	if len(ops) > 2 {
		return diag.ExtraOperand(ops[2])
	}
	var bounds [2]uint64
	for k, s := range ops {
		v, ok := numconv.ParseCount(s)
		if !ok {
			return diag.InvalidNumber(s)
		}
		bounds[k] = uint64(v)
	}
	lo, hi := max(bounds[0], 2), bounds[1]
	if hi < lo {
		return 0
	}
	if isqrt(hi) > 2_000_000 {
		// Sieving primes up to the root would cost more than testing
		// each number (Miller-Rabin is exact for 64-bit values).
		var line []byte
		for n := lo; ; n++ {
			if isPrime(n) {
				line = numconv.AppendUint(line[:0], n)
				stream.Write(append(line, '\n'))
			}
			if n == hi {
				break
			}
		}
		return 0
	}
	base := smallPrimes(isqrt(hi))
	var line []byte
	sieve := make([]bool, segment)
	for start := lo; start <= hi; start += segment {
		end := min(hi, start+segment-1) // inclusive
		clear(sieve)
		for _, q := range base {
			if q*q > end {
				break
			}
			first := max(q*q, (start+q-1)/q*q)
			for m := first; m <= end; m += q {
				sieve[m-start] = true
			}
		}
		for v := start; v <= end; v++ {
			if !sieve[v-start] {
				line = numconv.AppendUint(line[:0], v)
				stream.Write(append(line, '\n'))
			}
		}
		if end == hi {
			break
		}
	}
	return 0
}
