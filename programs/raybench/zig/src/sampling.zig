//! Deterministic sampling (spec/m3.md "Sampling"). All integer arithmetic
//! is unsigned 64-bit with wraparound. Public API: `randU64` / `rand01`.

const GOLDEN: u64 = 0x9e3779b97f4a7c15;
const INV53: f64 = 1.0 / 9007199254740992.0;

pub inline fn mix64(z0: u64) u64 {
    var z = z0;
    z = (z ^ (z >> 30)) *% 0xbf58476d1ce4e5b9;
    z = (z ^ (z >> 27)) *% 0x94d049bb133111eb;
    return z ^ (z >> 31);
}

pub fn randU64(seed: u64, pixel: u64, sample: u64, dim: u64) u64 {
    var h = mix64(seed +% GOLDEN);
    h = mix64(h ^ pixel);
    h = mix64(h ^ ((sample << 8) | dim));
    return h;
}

pub fn rand01(seed: u64, pixel: u64, sample: u64, dim: u64) f64 {
    return @as(f64, @floatFromInt(randU64(seed, pixel, sample, dim) >> 11)) * INV53;
}
