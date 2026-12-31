//! Ray-primitive intersection (spec m2.1): sphere, two-sided Möller–Trumbore
//! triangle, slab box test, and the linear-scan closest hit. All binary64 in
//! the spec's order; no mul_add.

use crate::scene::Prim;
use crate::vecmath::{cross, dot, sub, Vec3};

pub const ROBUST: f64 = 1.000000001;

/// Sphere hit: t with tmin < t <= tlim, or None. `d` must be normalized.
#[inline]
pub fn hit_sphere(o: Vec3, d: Vec3, c: Vec3, r: f64, tmin: f64, tlim: f64) -> Option<f64> {
    let oc = sub(o, c);
    let b = dot(oc, d);
    let cc = dot(oc, oc) - r * r;
    let disc = b * b - cc;
    if disc < 0.0 {
        return None;
    }
    let s = disc.sqrt();
    let t = -b - s;
    if t > tmin && t <= tlim {
        return Some(t);
    }
    let t = -b + s;
    if t > tmin && t <= tlim {
        return Some(t);
    }
    None
}

/// Two-sided Möller–Trumbore with e1 = v1 - v0, e2 = v2 - v0.
/// Returns (t, u, v) with tmin < t <= tlim.
#[inline]
pub fn hit_triangle(o: Vec3, d: Vec3, v0: Vec3, e1: Vec3, e2: Vec3, tmin: f64, tlim: f64) -> Option<(f64, f64, f64)> {
    let p = cross(d, e2);
    let det = dot(e1, p);
    if det == 0.0 {
        return None;
    }
    let inv = 1.0 / det;
    let s = sub(o, v0);
    let u = dot(s, p) * inv;
    if u < 0.0 || u > 1.0 {
        return None;
    }
    let q = cross(s, e1);
    let v = dot(d, q) * inv;
    if v < 0.0 || u + v > 1.0 {
        return None;
    }
    let t = dot(e2, q) * inv;
    if t > tmin && t <= tlim {
        Some((t, u, v))
    } else {
        None
    }
}

/// `a if a < b else b` (sign of zero and operand order matter).
#[inline]
pub fn fmin(a: f64, b: f64) -> f64 {
    if a < b {
        a
    } else {
        b
    }
}

/// `a if a > b else b`.
#[inline]
pub fn fmax(a: f64, b: f64) -> f64 {
    if a > b {
        a
    } else {
        b
    }
}

/// Primitive bounds (lo, hi) as the spec defines them.
pub fn prim_bounds(p: &Prim) -> ([f64; 3], [f64; 3]) {
    match p {
        Prim::Sphere { center: c, radius: r, .. } => {
            ([c.x - r, c.y - r, c.z - r], [c.x + r, c.y + r, c.z + r])
        }
        Prim::Triangle { v, .. } => {
            let a = |k: usize, w: &Vec3| -> f64 {
                match k {
                    0 => w.x,
                    1 => w.y,
                    _ => w.z,
                }
            };
            let mut lo = [0.0; 3];
            let mut hi = [0.0; 3];
            for k in 0..3 {
                lo[k] = fmin(fmin(a(k, &v[0]), a(k, &v[1])), a(k, &v[2]));
                hi[k] = fmax(fmax(a(k, &v[0]), a(k, &v[1])), a(k, &v[2]));
            }
            (lo, hi)
        }
    }
}

/// Intersection-ready primitive: triangle (v0, e1, e2) or sphere (c, r).
#[derive(Clone, Copy, Debug)]
pub struct GPrim {
    pub a: Vec3,
    pub b: Vec3,
    pub c: Vec3,
    pub id: u32,
    pub sphere: bool,
}

impl GPrim {
    pub fn new(id: u32, p: &Prim) -> GPrim {
        match p {
            Prim::Sphere { center, radius, .. } => GPrim {
                a: *center,
                b: Vec3::new(*radius, 0.0, 0.0),
                c: Vec3::new(0.0, 0.0, 0.0),
                id,
                sphere: true,
            },
            Prim::Triangle { v, .. } => GPrim { a: v[0], b: sub(v[1], v[0]), c: sub(v[2], v[0]), id, sphere: false },
        }
    }

    #[inline(always)]
    pub fn hit(&self, o: Vec3, d: Vec3, tmin: f64, tlim: f64) -> Option<f64> {
        if self.sphere {
            hit_sphere(o, d, self.a, self.b.x, tmin, tlim)
        } else {
            hit_triangle(o, d, self.a, self.b, self.c, tmin, tlim).map(|h| h.0)
        }
    }
}

/// A ray with its per-ray box-test data.
#[derive(Clone, Copy, Debug)]
pub struct Ray {
    pub oa: [f64; 3],
    pub da: [f64; 3],
    pub inv: [f64; 3],
}

impl Ray {
    #[inline]
    pub fn new(o: Vec3, d: Vec3) -> Ray {
        let da = [d.x, d.y, d.z];
        let mut inv = [0.0; 3];
        for k in 0..3 {
            if da[k] != 0.0 {
                inv[k] = 1.0 / da[k];
            }
        }
        Ray { oa: [o.x, o.y, o.z], da, inv }
    }
}

/// The part [near, far] of the ray that is between two planes of an axis.
#[inline(always)]
fn clip(r: &Ray, a: usize, lo: f64, hi: f64, near: f64, far: f64) -> Option<(f64, f64)> {
    if r.da[a] == 0.0 {
        return if r.oa[a] < lo || r.oa[a] > hi { None } else { Some((near, far)) };
    }
    let t1 = (lo - r.oa[a]) * r.inv[a];
    let t2 = (hi - r.oa[a]) * r.inv[a];
    let near = fmax(fmin(t2, t1), near);
    let far = fmin(fmax(t1, t2) * ROBUST, far);
    if near > far {
        None
    } else {
        Some((near, far))
    }
}

/// Slab test with ROBUST slack; returns tnear on a hit.
#[inline(always)]
pub fn hit_box(r: &Ray, lo: &[f64; 3], hi: &[f64; 3], tmin: f64, tlim: f64) -> Option<f64> {
    let (near, far) = clip(r, 0, lo[0], hi[0], tmin, tlim * ROBUST)?;
    let (near, far) = clip(r, 1, lo[1], hi[1], near, far)?;
    let (near, _) = clip(r, 2, lo[2], hi[2], near, far)?;
    Some(near)
}

#[derive(Clone, Copy, Debug, Default)]
pub struct Counters {
    pub nodes: u64,
    pub boxes: u64,
    pub prims: u64,
}

/// Linear scan in ID order over `geo` (indexed by ID). Returns (id or -1, t).
pub fn closest_brute(geo: &[GPrim], o: Vec3, d: Vec3, tmin: f64, tmax: f64, ctr: &mut Counters) -> (i64, f64) {
    let mut best_t = tmax;
    let mut best_id: i64 = -1;
    for g in geo {
        if let Some(t) = g.hit(o, d, tmin, best_t) {
            let pid = g.id as i64;
            if t < best_t || pid < best_id {
                best_t = t;
                best_id = pid;
            }
        }
    }
    ctr.prims += geo.len() as u64;
    (best_id, best_t)
}

#[cfg(test)]
mod tests {
    use super::*;
    use crate::vecmath::{normalize, TMAX, TMIN};

    fn v(x: f64, y: f64, z: f64) -> Vec3 {
        Vec3::new(x, y, z)
    }

    #[test]
    fn sphere_t_is_two() {
        let t = hit_sphere(v(0.0, 0.0, 0.0), v(0.0, 0.0, -1.0), v(0.0, 0.0, -3.0), 1.0, TMIN, TMAX);
        assert_eq!(t.unwrap().to_bits(), 0x4000000000000000);
        // Inclusive upper bound.
        assert_eq!(hit_sphere(v(0.0, 0.0, 0.0), v(0.0, 0.0, -1.0), v(0.0, 0.0, -3.0), 1.0, TMIN, 2.0), Some(2.0));
    }

    #[test]
    fn inside_sees_far_wall() {
        let t = hit_sphere(v(0.0, 0.0, 0.0), v(0.0, 0.0, -1.0), v(0.0, 0.0, 0.0), 2.0, TMIN, TMAX);
        assert_eq!(t, Some(2.0));
    }

    #[test]
    fn triangle_hand_cases() {
        // Same cases as reference/selftest_m2.py.
        let (v0, v1, v2) = (v(-1.0, -1.0, 0.0), v(1.0, -1.0, 0.0), v(-1.0, 1.0, 0.0));
        let (e1, e2) = (sub(v1, v0), sub(v2, v0));
        let t = |o: Vec3, d: Vec3| hit_triangle(o, d, v0, e1, e2, TMIN, TMAX);
        assert_eq!(t(v(-0.5, -0.5, 5.0), v(0.0, 0.0, -1.0)), Some((5.0, 0.25, 0.25)));
        assert_eq!(t(v(-0.5, -0.5, -2.0), v(0.0, 0.0, 1.0)), Some((2.0, 0.25, 0.25)));
        assert_eq!(t(v(-1.0, -1.0, 1.0), v(0.0, 0.0, -1.0)), Some((1.0, 0.0, 0.0)));
        assert_eq!(t(v(0.0, 0.0, 1.0), v(0.0, 0.0, -1.0)), Some((1.0, 0.5, 0.5)));
        assert_eq!(t(v(0.5, 0.5, 1.0), v(0.0, 0.0, -1.0)), None);
        assert_eq!(t(v(-2.0, 0.0, 0.0), v(1.0, 0.0, 0.0)), None);
        assert_eq!(t(v(-2.0, 0.0, 1.0), v(1.0, 0.0, 0.0)), None);
        assert_eq!(t(v(-0.5, -0.5, -1.0), v(0.0, 0.0, -1.0)), None);
        assert_eq!(t(v(-2.0, -0.5, 1e-9), normalize(v(1.0, 0.0, -1e-12))), None);
    }

    #[test]
    fn box_and_minmax() {
        assert_eq!(fmin(0.0, -0.0).to_bits(), (-0.0f64).to_bits());
        assert_eq!(fmax(-0.0, 0.0).to_bits(), 0.0f64.to_bits());
        let r = Ray::new(v(0.0, 0.0, 5.0), v(0.0, 0.0, -1.0));
        assert_eq!(hit_box(&r, &[-1.0, -1.0, -1.0], &[1.0, 1.0, 1.0], TMIN, TMAX), Some(4.0));
        assert_eq!(hit_box(&r, &[1.5, -1.0, -1.0], &[2.0, 1.0, 1.0], TMIN, TMAX), None);
        assert_eq!(hit_box(&r, &[-1.0, -1.0, -1.0], &[1.0, 1.0, 1.0], TMIN, 3.0), None);
        let r = Ray::new(v(0.0, 0.0, 5.0), v(-0.0, 0.0, -1.0));
        assert_eq!(hit_box(&r, &[0.0, -1.0, -1.0], &[1.0, 1.0, 1.0], TMIN, TMAX), Some(4.0));
    }
}
