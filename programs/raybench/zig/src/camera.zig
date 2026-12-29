//! Pinhole camera and primary rays (spec/m1.md, "Camera and primary rays").

const vec = @import("vec.zig");
const Vec3 = vec.Vec3;
const scene = @import("scene.zig");

pub const Ray = struct {
    o: Vec3,
    d: Vec3,
};

pub const Camera = struct {
    eye: Vec3,
    u: Vec3,
    v: Vec3,
    w: Vec3,
    h: f64,
    width: f64,
    height: f64,
    aspect: f64,

    pub fn init(sc: *const scene.Scene) Camera {
        const c = sc.camera;
        const w = vec.normalize(vec.sub(c.eye, c.look));
        const u = vec.normalize(vec.cross(c.up, w));
        const v = vec.cross(w, u);
        const width: f64 = @floatFromInt(sc.width);
        const height: f64 = @floatFromInt(sc.height);
        return .{
            .eye = c.eye,
            .u = u,
            .v = v,
            .w = w,
            .h = vec.tanHalfFov(c.fov),
            .width = width,
            .height = height,
            .aspect = width / height,
        };
    }

    /// Ray through pixel (i, j) at subpixel offset (sx, sy).
    pub fn ray(self: *const Camera, i: u32, j: u32, sx: f64, sy: f64) Ray {
        const fi: f64 = @floatFromInt(i);
        const fj: f64 = @floatFromInt(j);
        const px = (((2.0 * (fi + sx)) / self.width) - 1.0) * self.h * self.aspect;
        const py = (1.0 - ((2.0 * (fj + sy)) / self.height)) * self.h;
        const u = self.u;
        const v = self.v;
        const w = self.w;
        const d = Vec3{
            .x = (u.x * px + v.x * py) - w.x,
            .y = (u.y * px + v.y * py) - w.y,
            .z = (u.z * px + v.z * py) - w.z,
        };
        return .{ .o = self.eye, .d = vec.normalize(d) };
    }
};
