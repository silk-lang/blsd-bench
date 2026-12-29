//! Deterministic sampling (spec m3.1 "Sampling"). All integer arithmetic is
//! mod 2^64 (`wrapping_*`).

const GOLDEN: u64 = 0x9e3779b97f4a7c15;
/// 2^-53, exact.
const INV53: f64 = 1.0 / 9007199254740992.0;

#[inline]
pub fn mix64(mut z: u64) -> u64 {
    z = (z ^ (z >> 30)).wrapping_mul(0xbf58476d1ce4e5b9);
    z = (z ^ (z >> 27)).wrapping_mul(0x94d049bb133111eb);
    z ^ (z >> 31)
}

#[inline]
pub fn rand_u64(seed: u64, pixel: u64, sample: u64, dim: u64) -> u64 {
    let h = mix64(seed.wrapping_add(GOLDEN));
    let h = mix64(h ^ pixel);
    mix64(h ^ ((sample << 8) | dim))
}

#[inline]
pub fn rand01(seed: u64, pixel: u64, sample: u64, dim: u64) -> f64 {
    (rand_u64(seed, pixel, sample, dim) >> 11) as f64 * INV53
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn sampling_vectors() {
        // From fixtures/m3/sampling.json.
        assert_eq!(rand_u64(0, 0, 0, 0), 0x33fe8bd4f9c57863);
        assert_eq!(rand_u64(0, 0, 0, 1), 0x2aea2ec8299df491);
        assert_eq!(rand_u64(0, 12345, 3, 1), 0x5ace2fde06ba188c);
        assert_eq!(rand_u64(0, 4294967303, 1023, 1), 0xeba4c7d8be59b7c5);
        assert_eq!(rand01(0, 0, 0, 0), (0x33fe8bd4f9c57863u64 >> 11) as f64 / 9007199254740992.0);
    }
}
