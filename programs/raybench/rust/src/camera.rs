//! Pinhole camera and primary rays (spec m1.1).

use crate::scene::Scene;
use crate::vecmath::{cross, normalize, sub, tan_half_fov, Vec3};

pub struct Camera {
    pub eye: Vec3,
    pub u: Vec3,
    pub v: Vec3,
    pub w: Vec3,
    pub h: f64,
    pub width: f64,
    pub height: f64,
    pub aspect: f64,
}

impl Camera {
    pub fn new(sc: &Scene) -> Camera {
        let cam = &sc.camera;
        let w = normalize(sub(cam.eye, cam.look));
        let u = normalize(cross(cam.up, w));
        let v = cross(w, u);
        let h = tan_half_fov(cam.fov);
        let width = sc.width as f64;
        let height = sc.height as f64;
        let aspect = width / height;
        Camera { eye: cam.eye, u, v, w, h, width, height, aspect }
    }

    /// Primary ray through pixel (i, j) at subpixel offset (sx, sy).
    #[inline]
    pub fn ray(&self, i: u32, j: u32, sx: f64, sy: f64) -> (Vec3, Vec3) {
        let px = (((2.0 * (i as f64 + sx)) / self.width) - 1.0) * self.h * self.aspect;
        let py = (1.0 - ((2.0 * (j as f64 + sy)) / self.height)) * self.h;
        let (u, v, w) = (self.u, self.v, self.w);
        let d = Vec3::new(
            (u.x * px + v.x * py) - w.x,
            (u.y * px + v.y * py) - w.y,
            (u.z * px + v.z * py) - w.z,
        );
        (self.eye, normalize(d))
    }
}
