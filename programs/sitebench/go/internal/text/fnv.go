package text

const (
	fnvOffset = 0xcbf29ce484222325
	fnvPrime  = 0x100000001b3
)

// FNV1a64 returns the FNV-1a 64 hash of b.
func FNV1a64(b []byte) uint64 { return FNV1a64Add(fnvOffset, b) }

// FNV1a64Add continues an FNV-1a 64 hash h with the bytes of b.
func FNV1a64Add(h uint64, b []byte) uint64 {
	for _, c := range b {
		h = (h ^ uint64(c)) * fnvPrime
	}
	return h
}
