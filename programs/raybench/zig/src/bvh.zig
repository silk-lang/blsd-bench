//! BVH build, summary digest and closest-hit queries (spec/m2.md "BVH",
//! "Traversal"). Flat preorder node array; primitives are copied into a flat
//! intersection-ready array in leaf order, so a leaf's primitives are
//! contiguous.

const std = @import("std");
const vec = @import("vec.zig");
const Vec3 = vec.Vec3;
const scene = @import("scene.zig");
const isect = @import("intersect.zig");

pub const LEAF_MAX = 4;
const ROBUST = isect.ROBUST;

/// Interior: count == 0, left child is the next node, `a` = right child.
/// Leaf: count 1..4, `a` = offset into the ordered primitive array.
pub const Node = struct {
    lo: [3]f64,
    hi: [3]f64,
    a: u32,
    count: u32,
};

pub const Kind = enum(u32) { sphere, triangle };

/// Sphere: p0 = center, p1.x = radius. Triangle: p0 = v0, p1 = e1, p2 = e2.
pub const GPrim = struct {
    p0: Vec3,
    p1: Vec3,
    p2: Vec3,
    id: u32,
    kind: Kind,

    pub fn init(p: scene.Primitive, id: u32) GPrim {
        return switch (p.shape) {
            .sphere => |s| .{ .p0 = s.center, .p1 = Vec3.init(s.radius, 0, 0), .p2 = Vec3.init(0, 0, 0), .id = id, .kind = .sphere },
            .triangle => |t| .{ .p0 = t.v0, .p1 = vec.sub(t.v1, t.v0), .p2 = vec.sub(t.v2, t.v0), .id = id, .kind = .triangle },
        };
    }

    pub inline fn hit(g: *const GPrim, o: Vec3, d: Vec3, tmin: f64, tlim: f64) ?f64 {
        return switch (g.kind) {
            .sphere => isect.hitSphere(o, d, g.p0, g.p1.x, tmin, tlim),
            .triangle => isect.hitTriangle(o, d, g.p0, g.p1, g.p2, tmin, tlim),
        };
    }
};

inline fn fmin(a: f64, b: f64) f64 {
    return if (a < b) a else b;
}

inline fn fmax(a: f64, b: f64) f64 {
    return if (a > b) a else b;
}

const Box = struct { lo: [3]f64, hi: [3]f64 };

fn primBounds(p: scene.Primitive) Box {
    switch (p.shape) {
        .sphere => |s| {
            const c = s.center;
            const r = s.radius;
            return .{ .lo = .{ c.x - r, c.y - r, c.z - r }, .hi = .{ c.x + r, c.y + r, c.z + r } };
        },
        .triangle => |t| {
            const a = [3]f64{ t.v0.x, t.v0.y, t.v0.z };
            const b = [3]f64{ t.v1.x, t.v1.y, t.v1.z };
            const c = [3]f64{ t.v2.x, t.v2.y, t.v2.z };
            var bx: Box = undefined;
            inline for (0..3) |k| {
                bx.lo[k] = fmin(fmin(a[k], b[k]), c[k]);
                bx.hi[k] = fmax(fmax(a[k], b[k]), c[k]);
            }
            return bx;
        },
    }
}

pub const Counters = struct {
    nodes: u64 = 0,
    boxes: u64 = 0,
    prims: u64 = 0,
};

pub const Bvh = struct {
    nodes: []Node,
    /// Final permutation of primitive IDs (leaf order).
    order: []u32,
    /// Primitives in leaf order.
    geo: []GPrim,
    leaves: usize,
    depth: usize,

    pub fn deinit(self: *Bvh, gpa: std.mem.Allocator) void {
        gpa.free(self.nodes);
        gpa.free(self.order);
        gpa.free(self.geo);
    }

    /// Traversal stack entries needed for any ray.
    pub fn stackSize(self: *const Bvh) usize {
        return self.depth + 2;
    }

    pub fn digest(self: *const Bvh) u64 {
        var h: Fnv = .{};
        for (self.nodes) |nd| {
            if (nd.count == 0) {
                h.byte(0);
                h.u32le(nd.a);
            } else {
                h.byte(1);
                h.u32le(nd.count);
                for (self.order[nd.a .. nd.a + nd.count]) |id| h.u32le(id);
            }
            for (nd.lo) |x| h.u64le(@bitCast(x));
            for (nd.hi) |x| h.u64le(@bitCast(x));
        }
        return h.h;
    }

    /// The `build --out` summary text.
    pub fn summary(self: *const Bvh, buf: []u8, nprims: usize) []const u8 {
        return std.fmt.bufPrint(buf, "raybench-bvh 1\nprimitives {d}\nnodes {d}\nleaves {d}\ndepth {d}\ndigest {x:0>16}\n", .{
            nprims, self.nodes.len, self.leaves, self.depth, self.digest(),
        }) catch unreachable;
    }

    /// Closest hit through the BVH with exact counters. `stack` must hold
    /// at least stackSize() entries.
    pub fn closest(self: *const Bvh, o: Vec3, d: Vec3, ctr: *Counters, stack: []StackEntry) isect.Hit {
        return self.closestLim(o, d, isect.TMAX, ctr, stack);
    }

    /// Closest hit with tmin < t <= tlim (tlim is the initial best_t).
    pub fn closestLim(self: *const Bvh, o: Vec3, d: Vec3, tlim: f64, ctr: *Counters, stack: []StackEntry) isect.Hit {
        const tmin = isect.TMIN;
        var best_t: f64 = tlim;
        var best_id: i64 = -1;
        const nodes = self.nodes;
        if (nodes.len == 0) return .{ .id = best_id, .t = best_t };
        const ray = BoxRay.init(o, d);
        var n_nodes: u64 = 0;
        var n_boxes: u64 = 1;
        var n_prims: u64 = 0;
        defer {
            ctr.nodes += n_nodes;
            ctr.boxes += n_boxes;
            ctr.prims += n_prims;
        }
        const tn0 = ray.hit(&nodes[0], tmin, best_t) orelse return .{ .id = best_id, .t = best_t };
        stack[0] = .{ .idx = 0, .tn = tn0 };
        var sp: usize = 1;
        while (sp > 0) {
            sp -= 1;
            const e = stack[sp];
            if (e.tn > best_t * ROBUST) continue;
            n_nodes += 1;
            const nd = &nodes[e.idx];
            if (nd.count != 0) {
                const first = nd.a;
                for (self.geo[first .. first + nd.count]) |*g| {
                    n_prims += 1;
                    if (g.hit(o, d, tmin, best_t)) |t| {
                        const pid: i64 = g.id;
                        if (t < best_t or pid < best_id) {
                            best_t = t;
                            best_id = pid;
                        }
                    }
                }
                continue;
            }
            const li = e.idx + 1;
            const ri = nd.a;
            n_boxes += 2;
            const tl = ray.hit(&nodes[li], tmin, best_t);
            const tr = ray.hit(&nodes[ri], tmin, best_t);
            if (tl) |l| {
                if (tr) |r| {
                    if (r < l) {
                        stack[sp] = .{ .idx = li, .tn = l };
                        stack[sp + 1] = .{ .idx = ri, .tn = r };
                    } else {
                        stack[sp] = .{ .idx = ri, .tn = r };
                        stack[sp + 1] = .{ .idx = li, .tn = l };
                    }
                    sp += 2;
                } else {
                    stack[sp] = .{ .idx = li, .tn = l };
                    sp += 1;
                }
            } else if (tr) |r| {
                stack[sp] = .{ .idx = ri, .tn = r };
                sp += 1;
            }
        }
        return .{ .id = best_id, .t = best_t };
    }
};

pub const StackEntry = struct { idx: u32, tn: f64 };

/// Per-ray data for the slab test.
const BoxRay = struct {
    o: [3]f64,
    inv: [3]f64,
    zero: [3]bool,

    inline fn init(o: Vec3, d: Vec3) BoxRay {
        const dd = [3]f64{ d.x, d.y, d.z };
        var r: BoxRay = .{ .o = .{ o.x, o.y, o.z }, .inv = undefined, .zero = undefined };
        inline for (0..3) |a| {
            r.zero[a] = dd[a] == 0.0;
            r.inv[a] = if (r.zero[a]) 0.0 else 1.0 / dd[a];
        }
        return r;
    }

    inline fn hit(r: *const BoxRay, nd: *const Node, tmin: f64, tlim: f64) ?f64 {
        var tnear = tmin;
        var tfar = tlim * ROBUST;
        inline for (0..3) |a| {
            if (r.zero[a]) {
                if (r.o[a] < nd.lo[a] or r.o[a] > nd.hi[a]) return null;
            } else {
                var t1 = (nd.lo[a] - r.o[a]) * r.inv[a];
                var t2 = (nd.hi[a] - r.o[a]) * r.inv[a];
                if (t1 > t2) {
                    const tmp = t1;
                    t1 = t2;
                    t2 = tmp;
                }
                t2 = t2 * ROBUST;
                if (t1 > tnear) tnear = t1;
                if (t2 < tfar) tfar = t2;
                if (tnear > tfar) return null;
            }
        }
        return tnear;
    }
};

const Fnv = struct {
    h: u64 = 0xcbf29ce484222325,

    inline fn byte(self: *Fnv, b: u8) void {
        self.h ^= b;
        self.h *%= 0x100000001b3;
    }

    inline fn u32le(self: *Fnv, v: u32) void {
        inline for (0..4) |k| self.byte(@truncate(v >> (8 * k)));
    }

    inline fn u64le(self: *Fnv, v: u64) void {
        inline for (0..8) |k| self.byte(@truncate(v >> (8 * k)));
    }
};

const SortCtx = struct {
    cent: []const [3]f64,
    axis: usize,

    fn lessThan(c: SortCtx, a: u32, b: u32) bool {
        const ka = c.cent[a][c.axis];
        const kb = c.cent[b][c.axis];
        return ka < kb or (ka == kb and a < b);
    }
};

const Builder = struct {
    bounds: []const Box,
    cent: []const [3]f64,
    ids: []u32,
    nodes: std.ArrayList(Node),
    leaves: usize = 0,
    depth: usize = 0,

    /// Builds the subtree over ids[s..e] in preorder; returns its index.
    fn rec(self: *Builder, s: usize, e: usize, depth: usize) u32 {
        if (depth > self.depth) self.depth = depth;
        const ids = self.ids;
        var lo = self.bounds[ids[s]].lo;
        var hi = self.bounds[ids[s]].hi;
        for (ids[s + 1 .. e]) |id| {
            const b = &self.bounds[id];
            inline for (0..3) |a| {
                lo[a] = fmin(lo[a], b.lo[a]);
                hi[a] = fmax(hi[a], b.hi[a]);
            }
        }
        const idx: u32 = @intCast(self.nodes.items.len);
        const cnt = e - s;
        if (cnt <= LEAF_MAX) {
            self.nodes.appendAssumeCapacity(.{ .lo = lo, .hi = hi, .a = @intCast(s), .count = @intCast(cnt) });
            self.leaves += 1;
            return idx;
        }
        var clo = self.cent[ids[s]];
        var chi = clo;
        for (ids[s + 1 .. e]) |id| {
            const c = &self.cent[id];
            inline for (0..3) |a| {
                clo[a] = fmin(clo[a], c[a]);
                chi[a] = fmax(chi[a], c[a]);
            }
        }
        var ext: [3]f64 = undefined;
        inline for (0..3) |a| ext[a] = chi[a] - clo[a];
        var axis: usize = 0;
        if (ext[1] > ext[axis]) axis = 1;
        if (ext[2] > ext[axis]) axis = 2;
        // Keys (center, id) are unique, so an unstable sort gives the same
        // order as the stable sort of the spec.
        std.mem.sortUnstable(u32, ids[s..e], SortCtx{ .cent = self.cent, .axis = axis }, SortCtx.lessThan);
        const mid = s + cnt / 2;
        self.nodes.appendAssumeCapacity(.{ .lo = lo, .hi = hi, .a = 0, .count = 0 });
        _ = self.rec(s, mid, depth + 1);
        const r = self.rec(mid, e, depth + 1);
        self.nodes.items[idx].a = r;
        return idx;
    }
};

pub fn build(gpa: std.mem.Allocator, prims: []const scene.Primitive) !Bvh {
    const n = prims.len;
    const order = try gpa.alloc(u32, n);
    errdefer gpa.free(order);
    for (order, 0..) |*x, i| x.* = @intCast(i);
    if (n == 0) {
        return .{ .nodes = try gpa.alloc(Node, 0), .order = order, .geo = try gpa.alloc(GPrim, 0), .leaves = 0, .depth = 0 };
    }
    const bounds = try gpa.alloc(Box, n);
    defer gpa.free(bounds);
    const cent = try gpa.alloc([3]f64, n);
    defer gpa.free(cent);
    for (prims, 0..) |p, i| {
        const b = primBounds(p);
        bounds[i] = b;
        inline for (0..3) |a| cent[i][a] = (b.lo[a] + b.hi[a]) * 0.5;
    }
    var b = Builder{
        .bounds = bounds,
        .cent = cent,
        .ids = order,
        .nodes = try std.ArrayList(Node).initCapacity(gpa, 2 * n),
    };
    errdefer b.nodes.deinit(gpa);
    _ = b.rec(0, n, 0);
    const geo = try gpa.alloc(GPrim, n);
    for (geo, order) |*g, id| g.* = GPrim.init(prims[id], id);
    return .{
        .nodes = try b.nodes.toOwnedSlice(gpa),
        .order = order,
        .geo = geo,
        .leaves = b.leaves,
        .depth = b.depth,
    };
}

/// Primitives in ID order for the linear scan.
pub fn geometry(gpa: std.mem.Allocator, prims: []const scene.Primitive) ![]GPrim {
    const geo = try gpa.alloc(GPrim, prims.len);
    for (geo, prims, 0..) |*g, p, i| g.* = GPrim.init(p, @intCast(i));
    return geo;
}

/// Linear scan in ID order (`--mode brute`).
pub fn closestBrute(geo: []const GPrim, o: Vec3, d: Vec3, ctr: *Counters) isect.Hit {
    var best_t: f64 = isect.TMAX;
    var best_id: i64 = -1;
    for (geo) |*g| {
        if (g.hit(o, d, isect.TMIN, best_t)) |t| {
            const pid: i64 = g.id;
            if (t < best_t or pid < best_id) {
                best_t = t;
                best_id = pid;
            }
        }
    }
    ctr.prims += geo.len;
    return .{ .id = best_id, .t = best_t };
}
