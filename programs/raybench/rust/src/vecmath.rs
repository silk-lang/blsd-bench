//! Binary64 vector math in exactly the order spec m1.1 prescribes.
//! Never use mul_add or any libm call other than sqrt here.

pub const PI: f64 = 3.141592653589793;
pub const TMIN: f64 = 1e-9;
pub const TMAX: f64 = 1e30;

#[derive(Clone, Copy, Debug, PartialEq)]
pub struct Vec3 {
    pub x: f64,
    pub y: f64,
    pub z: f64,
}

impl Vec3 {
    #[inline]
    pub const fn new(x: f64, y: f64, z: f64) -> Vec3 {
        Vec3 { x, y, z }
    }
}

#[inline]
pub fn sub(a: Vec3, b: Vec3) -> Vec3 {
    Vec3::new(a.x - b.x, a.y - b.y, a.z - b.z)
}

#[inline]
pub fn dot(a: Vec3, b: Vec3) -> f64 {
    (a.x * b.x + a.y * b.y) + a.z * b.z
}

#[inline]
pub fn cross(a: Vec3, b: Vec3) -> Vec3 {
    Vec3::new(
        a.y * b.z - a.z * b.y,
        a.z * b.x - a.x * b.z,
        a.x * b.y - a.y * b.x,
    )
}

#[inline]
pub fn length(a: Vec3) -> f64 {
    dot(a, a).sqrt()
}

#[inline]
pub fn normalize(a: Vec3) -> Vec3 {
    let l = length(a);
    Vec3::new(a.x / l, a.y / l, a.z / l)
}

/// tan(fov/2) without libm: fixed Taylor series, Horner order (spec m1.1).
pub fn tan_half_fov(fov: f64) -> f64 {
    let x = fov * (PI / 360.0);
    let x2 = x * x;
    let mut sa = [0.0f64; 11];
    let mut ca = [0.0f64; 11];
    sa[0] = 1.0;
    ca[0] = 1.0;
    for k in 1..=10i64 {
        sa[k as usize] = sa[(k - 1) as usize] / (-((2 * k) * (2 * k + 1))) as f64;
        ca[k as usize] = ca[(k - 1) as usize] / (-((2 * k - 1) * (2 * k))) as f64;
    }
    let mut ps = sa[10];
    let mut pc = ca[10];
    for k in (0..=9).rev() {
        ps = ps * x2 + sa[k];
        pc = pc * x2 + ca[k];
    }
    (x * ps) / pc
}

#[cfg(test)]
mod tests {
    use super::*;

    #[test]
    fn tan_bits() {
        assert_eq!(tan_half_fov(90.0).to_bits(), 0x3fefffffffffffff);
        assert_eq!(tan_half_fov(37.5).to_bits(), 0x3fd5b99e5b13976d);
    }

    #[test]
    fn normalize_bits() {
        let n = normalize(Vec3::new(1.0, 2.0, 3.0));
        assert_eq!(n.x.to_bits(), 0x3fd11acee560242a);
        assert_eq!(n.z.to_bits(), 0x3fe9a8365810363f);
    }
}
