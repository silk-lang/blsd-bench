//! Binary ray streams (RBRAYS1) and hit records (RBHITS1), spec/m2.md.

const std = @import("std");
const vec = @import("vec.zig");
const Vec3 = vec.Vec3;

pub const RAYS_MAGIC = "RBRAYS1\n";
pub const HITS_MAGIC = "RBHITS1\n";
pub const MAX_RAYS: u64 = 100_000_000;

inline fn f64At(data: []const u8, off: usize) f64 {
    return @bitCast(std.mem.readInt(u64, data[off..][0..8], .little));
}

/// Validated view of a ray file; rays are decoded on access.
pub const Rays = struct {
    data: []const u8,
    count: usize,

    pub inline fn get(self: Rays, i: usize) struct { o: Vec3, d: Vec3 } {
        const b = 16 + 48 * i;
        const d = self.data;
        return .{
            .o = Vec3.init(f64At(d, b), f64At(d, b + 8), f64At(d, b + 16)),
            .d = Vec3.init(f64At(d, b + 24), f64At(d, b + 32), f64At(d, b + 40)),
        };
    }
};

/// Returns null (with a message) on any validation failure.
pub fn parse(data: []const u8, msg: *[]const u8) ?Rays {
    if (data.len < 16 or !std.mem.eql(u8, data[0..8], RAYS_MAGIC)) {
        msg.* = "bad ray file header";
        return null;
    }
    const n = std.mem.readInt(u64, data[8..16], .little);
    if (n > MAX_RAYS or data.len != 16 + 48 * n) {
        msg.* = "bad ray file size";
        return null;
    }
    const count: usize = @intCast(n);
    var i: usize = 0;
    while (i < count) : (i += 1) {
        const b = 16 + 48 * i;
        var v: [6]f64 = undefined;
        for (&v, 0..) |*x, k| x.* = f64At(data, b + 8 * k);
        for (v) |x| if (!std.math.isFinite(x)) {
            msg.* = "non-finite ray";
            return null;
        };
        if (v[3] == 0.0 and v[4] == 0.0 and v[5] == 0.0) {
            msg.* = "zero ray direction";
            return null;
        }
    }
    return .{ .data = data, .count = count };
}

/// Hit file buffer: header plus 16 bytes per ray.
pub fn allocHits(gpa: std.mem.Allocator, n: usize) ![]u8 {
    const buf = try gpa.alloc(u8, 16 + 16 * n);
    @memcpy(buf[0..8], HITS_MAGIC);
    std.mem.writeInt(u64, buf[8..16], n, .little);
    return buf;
}

pub inline fn putHit(buf: []u8, i: usize, id: i64, t: f64) void {
    const b = 16 + 16 * i;
    std.mem.writeInt(i64, buf[b..][0..8], id, .little);
    const tt: u64 = if (id >= 0) @bitCast(t) else 0;
    std.mem.writeInt(u64, buf[b + 8 ..][0..8], tt, .little);
}
