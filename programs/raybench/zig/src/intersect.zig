//! Ray-primitive intersection (spec/m1.md "Sphere intersection", spec/m2.md
//! "Intersection"). All binary64 in the order written; the upper bound is
//! inclusive: a hit is tmin < t <= tlim.

const vec = @import("vec.zig");
const Vec3 = vec.Vec3;

pub const TMIN: f64 = 1e-9;
pub const TMAX: f64 = 1e30;
pub const ROBUST: f64 = 1.000000001;

/// Returns t, or null on a miss. `d` must be normalized.
pub inline fn hitSphere(o: Vec3, d: Vec3, c: Vec3, r: f64, tmin: f64, tlim: f64) ?f64 {
    const oc = vec.sub(o, c);
    const b = vec.dot(oc, d);
    const cc = vec.dot(oc, oc) - r * r;
    const disc = b * b - cc;
    if (disc < 0.0) return null;
    const s = @sqrt(disc);
    var t = -b - s;
    if (t > tmin and t <= tlim) return t;
    t = -b + s;
    if (t > tmin and t <= tlim) return t;
    return null;
}

/// Two-sided Moller-Trumbore with e1 = v1 - v0, e2 = v2 - v0.
pub inline fn hitTriangle(o: Vec3, d: Vec3, v0: Vec3, e1: Vec3, e2: Vec3, tmin: f64, tlim: f64) ?f64 {
    const p = vec.cross(d, e2);
    const det = vec.dot(e1, p);
    if (det == 0.0) return null;
    const inv = 1.0 / det;
    const s = vec.sub(o, v0);
    const u = vec.dot(s, p) * inv;
    if (u < 0.0 or u > 1.0) return null;
    const q = vec.cross(s, e1);
    const v = vec.dot(d, q) * inv;
    if (v < 0.0 or u + v > 1.0) return null;
    const t = vec.dot(e2, q) * inv;
    if (t > tmin and t <= tlim) return t;
    return null;
}

pub const Bary = struct { t: f64, u: f64, v: f64 };

/// The same test as hitTriangle, also returning the barycentrics u, v.
pub inline fn hitTriangleUV(o: Vec3, d: Vec3, v0: Vec3, e1: Vec3, e2: Vec3, tmin: f64, tlim: f64) ?Bary {
    const p = vec.cross(d, e2);
    const det = vec.dot(e1, p);
    if (det == 0.0) return null;
    const inv = 1.0 / det;
    const s = vec.sub(o, v0);
    const u = vec.dot(s, p) * inv;
    if (u < 0.0 or u > 1.0) return null;
    const q = vec.cross(s, e1);
    const v = vec.dot(d, q) * inv;
    if (v < 0.0 or u + v > 1.0) return null;
    const t = vec.dot(e2, q) * inv;
    if (t > tmin and t <= tlim) return .{ .t = t, .u = u, .v = v };
    return null;
}

pub const Hit = struct {
    /// Primitive ID, or -1 on a miss.
    id: i64,
    t: f64,
};
