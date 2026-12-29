// Package sampling is the deterministic counter-based sampler of
// spec/m3.md. All integer arithmetic wraps mod 2^64.
package sampling

// Mix64 is the spec's 64-bit finalizer.
func Mix64(z uint64) uint64 {
	z = (z ^ (z >> 30)) * 0xbf58476d1ce4e5b9
	z = (z ^ (z >> 27)) * 0x94d049bb133111eb
	return z ^ (z >> 31)
}

// RandU64 is the spec's counter-based generator.
func RandU64(seed, pixel, sample, dim uint64) uint64 {
	h := Mix64(seed + 0x9e3779b97f4a7c15)
	h = Mix64(h ^ pixel)
	return Mix64(h ^ ((sample << 8) | dim))
}

// Rand01 maps RandU64 to [0, 1) with 53 bits.
func Rand01(seed, pixel, sample, dim uint64) float64 {
	return float64(RandU64(seed, pixel, sample, dim)>>11) * (1.0 / 9007199254740992.0)
}
