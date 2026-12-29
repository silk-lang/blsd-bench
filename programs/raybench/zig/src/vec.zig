//! Binary64 vector math in the exact evaluation order of spec/m1.md
//! ("Arithmetic"). Only @sqrt from the math library; no @mulAdd.

pub const PI: f64 = 3.141592653589793;

pub const Vec3 = struct {
    x: f64,
    y: f64,
    z: f64,

    pub fn init(x: f64, y: f64, z: f64) Vec3 {
        return .{ .x = x, .y = y, .z = z };
    }
};

pub fn sub(a: Vec3, b: Vec3) Vec3 {
    return .{ .x = a.x - b.x, .y = a.y - b.y, .z = a.z - b.z };
}

pub fn add(a: Vec3, b: Vec3) Vec3 {
    return .{ .x = a.x + b.x, .y = a.y + b.y, .z = a.z + b.z };
}

pub fn scale(a: Vec3, s: f64) Vec3 {
    return .{ .x = a.x * s, .y = a.y * s, .z = a.z * s };
}

/// dot(a,b) = (a.x*b.x + a.y*b.y) + a.z*b.z
pub fn dot(a: Vec3, b: Vec3) f64 {
    return (a.x * b.x + a.y * b.y) + a.z * b.z;
}

pub fn cross(a: Vec3, b: Vec3) Vec3 {
    return .{
        .x = a.y * b.z - a.z * b.y,
        .y = a.z * b.x - a.x * b.z,
        .z = a.x * b.y - a.y * b.x,
    };
}

pub fn length(a: Vec3) f64 {
    return @sqrt(dot(a, a));
}

pub fn normalize(a: Vec3) Vec3 {
    const l = length(a);
    return .{ .x = a.x / l, .y = a.y / l, .z = a.z / l };
}

/// Libm-free tan(fov/2): fixed Taylor series in Horner order (spec/m1.md).
pub fn tanHalfFov(fov: f64) f64 {
    const x = fov * (PI / 360.0);
    const x2 = x * x;
    var sa: [11]f64 = undefined;
    var ca: [11]f64 = undefined;
    sa[0] = 1.0;
    ca[0] = 1.0;
    var k: i64 = 1;
    while (k <= 10) : (k += 1) {
        const i: usize = @intCast(k);
        sa[i] = sa[i - 1] / @as(f64, @floatFromInt(-((2 * k) * (2 * k + 1))));
        ca[i] = ca[i - 1] / @as(f64, @floatFromInt(-((2 * k - 1) * (2 * k))));
    }
    var ps = sa[10];
    var pc = ca[10];
    var j: usize = 10;
    while (j > 0) {
        j -= 1;
        ps = ps * x2 + sa[j];
        pc = pc * x2 + ca[j];
    }
    return (x * ps) / pc;
}
