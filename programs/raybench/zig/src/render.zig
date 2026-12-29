//! Shaded tile renderer (spec/m3.md): Lambert + ambient + hard shadows,
//! mirror, glass, textures, jittered samples, 16x16 tiles handed out by a
//! shared atomic counter to `--workers` threads.

const std = @import("std");
const scene = @import("scene.zig");
const camera = @import("camera.zig");
const bvh_mod = @import("bvh.zig");
const isect = @import("intersect.zig");
const vec = @import("vec.zig");
const sampling = @import("sampling.zig");
const Vec3 = vec.Vec3;

pub const TILE: u32 = 16;
const OFFSET: f64 = 1e-6;

const Color = [3]f64;

inline fn c255(c: [3]u8) Color {
    return .{
        @as(f64, @floatFromInt(c[0])) / 255.0,
        @as(f64, @floatFromInt(c[1])) / 255.0,
        @as(f64, @floatFromInt(c[2])) / 255.0,
    };
}

/// Ambient term scale: `acc = (alb * amb) * AMBIENT_GAIN` per channel.
const AMBIENT_GAIN: f64 = 1.0;

/// The shared material (scene.Material) plus its color as floats.
const RMat = struct {
    m: *const scene.Material,
    col: Color,
};

/// Per-worker statistics, summed after the join.
pub const Stats = struct {
    ctr: bvh_mod.Counters = .{},
    primary: u64 = 0,
    shadow: u64 = 0,
    secondary: u64 = 0,
    tiles: u64 = 0,
};

pub const Settings = struct {
    spp: u32,
    depth: u32,
    seed: u64,
    workers: u32,
};

const Shared = struct {
    sc: *const scene.Scene,
    bvh: *const bvh_mod.Bvh,
    /// Primitives in ID order.
    geo: []const bvh_mod.GPrim,
    /// Material index per primitive ID.
    pmat: []const u32,
    mats: []const RMat,
    bg: Color,
    cam: camera.Camera,
    set: Settings,
    tiles_x: u32,
    ntiles: u32,
    pixels: []u8,
    next: std.atomic.Value(u32),
};

const Worker = struct {
    sh: *Shared,
    stack: []bvh_mod.StackEntry,
    st: Stats = .{},

    fn run(w: *Worker) void {
        const sh = w.sh;
        const width = sh.sc.width;
        const height = sh.sc.height;
        while (true) {
            const t = sh.next.fetchAdd(1, .monotonic);
            if (t >= sh.ntiles) break;
            w.st.tiles += 1;
            const x0 = (t % sh.tiles_x) * TILE;
            const y0 = (t / sh.tiles_x) * TILE;
            const x1 = @min(x0 + TILE, width);
            const y1 = @min(y0 + TILE, height);
            var j = y0;
            while (j < y1) : (j += 1) {
                var i = x0;
                while (i < x1) : (i += 1) {
                    const k = (@as(usize, j) * width + i) * 3;
                    w.pixel(i, j, sh.pixels[k..][0..3]);
                }
            }
        }
    }

    fn pixel(w: *Worker, i: u32, j: u32, out: *[3]u8) void {
        const sh = w.sh;
        const spp = sh.set.spp;
        const pix: u64 = @as(u64, j) * sh.sc.width + i;
        var acc: Color = .{ 0.0, 0.0, 0.0 };
        var s: u32 = 0;
        while (s < spp) : (s += 1) {
            var sx: f64 = 0.5;
            var sy: f64 = 0.5;
            if (spp != 1) {
                sx = sampling.rand01(sh.set.seed, pix, s, 0);
                sy = sampling.rand01(sh.set.seed, pix, s, 1);
            }
            const r = sh.cam.ray(i, j, sx, sy);
            w.st.primary += 1;
            const c = w.trace(r.o, r.d, sh.set.depth);
            inline for (0..3) |a| acc[a] = acc[a] + c[a];
        }
        const n: f64 = @floatFromInt(spp);
        inline for (0..3) |a| out[a] = quantize(acc[a] / n);
    }

    inline fn closest(w: *Worker, o: Vec3, d: Vec3, tlim: f64) isect.Hit {
        return w.sh.bvh.closestLim(o, d, tlim, &w.st.ctr, w.stack);
    }

    fn trace(w: *Worker, o: Vec3, d: Vec3, k: u32) Color {
        const sh = w.sh;
        const hit = w.closest(o, d, isect.TMAX);
        if (hit.id < 0) return sh.bg;
        const pid: usize = @intCast(hit.id);
        const mat = &sh.mats[sh.pmat[pid]];
        if (mat.m.kind == .flat) return mat.col;
        const t = hit.t;
        const p = Vec3{ .x = o.x + d.x * t, .y = o.y + d.y * t, .z = o.z + d.z * t };
        const g = &sh.geo[pid];
        var ng: Vec3 = undefined;
        var uv: [2]f64 = undefined;
        switch (g.kind) {
            .sphere => {
                ng = vec.normalize(vec.sub(p, g.p0));
                uv = .{ 0.5 + ng.x * 0.5, 0.5 + ng.y * 0.5 };
            },
            .triangle => {
                ng = vec.normalize(vec.cross(g.p1, g.p2));
                if (mat.m.kind == .textured) {
                    const b = isect.hitTriangleUV(o, d, g.p0, g.p1, g.p2, isect.TMIN, isect.TMAX) orelse
                        isect.Bary{ .t = t, .u = 0.0, .v = 0.0 };
                    if (sh.sc.prims[pid].shape.triangle.uv) |tc| {
                        const wb = (1.0 - b.u) - b.v;
                        uv = .{
                            (tc[0][0] * wb + tc[1][0] * b.u) + tc[2][0] * b.v,
                            (tc[0][1] * wb + tc[1][1] * b.u) + tc[2][1] * b.v,
                        };
                    } else uv = .{ b.u, b.v };
                }
            },
        }
        var n = ng;
        var front = true;
        if (!(vec.dot(d, ng) < 0.0)) {
            n = .{ .x = -ng.x, .y = -ng.y, .z = -ng.z };
            front = false;
        }
        switch (mat.m.kind) {
            .diffuse, .textured => {
                const alb = if (mat.m.kind == .diffuse) mat.col else texel(&mat.m.tex.?, uv[0], uv[1]);
                return w.shade(p, n, alb);
            },
            else => {},
        }
        if (k == 0) return .{ 0.0, 0.0, 0.0 };
        if (mat.m.kind == .mirror) {
            w.st.secondary += 1;
            const c = w.trace(offset(p, n, OFFSET), reflect(d, n), k - 1);
            return .{ mat.col[0] * c[0], mat.col[1] * c[1], mat.col[2] * c[2] };
        }
        // glass
        const ior = mat.m.ior;
        const eta = if (front) 1.0 / ior else ior;
        const cosi = -vec.dot(d, n);
        const kk = 1.0 - (eta * eta) * (1.0 - cosi * cosi);
        w.st.secondary += 1;
        if (kk < 0.0) return w.trace(offset(p, n, OFFSET), reflect(d, n), k - 1);
        const f = eta * cosi - @sqrt(kk);
        const tdir = vec.normalize(.{ .x = d.x * eta + n.x * f, .y = d.y * eta + n.y * f, .z = d.z * eta + n.z * f });
        return w.trace(offset(p, n, -OFFSET), tdir, k - 1);
    }

    fn shade(w: *Worker, p: Vec3, n: Vec3, alb: Color) Color {
        const sc = w.sh.sc;
        const amb = sc.ambient;
        var acc: Color = .{ (alb[0] * amb[0]) * AMBIENT_GAIN, (alb[1] * amb[1]) * AMBIENT_GAIN, (alb[2] * amb[2]) * AMBIENT_GAIN };
        const so = offset(p, n, OFFSET);
        for (sc.lights) |*lt| {
            const L = vec.sub(lt.pos, p);
            const dist2 = vec.dot(L, L);
            const dist = @sqrt(dist2);
            if (dist == 0.0) continue;
            const l = Vec3{ .x = L.x / dist, .y = L.y / dist, .z = L.z / dist };
            const ndl = vec.dot(n, l);
            if (ndl <= 0.0) continue;
            w.st.shadow += 1;
            if (w.closest(so, l, dist).id >= 0) continue;
            const f = ndl / dist2;
            inline for (0..3) |a| acc[a] = acc[a] + alb[a] * (lt.li[a] * f);
        }
        return acc;
    }
};

inline fn offset(p: Vec3, n: Vec3, s: f64) Vec3 {
    return .{ .x = p.x + n.x * s, .y = p.y + n.y * s, .z = p.z + n.z * s };
}

inline fn reflect(d: Vec3, n: Vec3) Vec3 {
    const dn2 = 2.0 * vec.dot(d, n);
    return vec.normalize(.{ .x = d.x - n.x * dn2, .y = d.y - n.y * dn2, .z = d.z - n.z * dn2 });
}

fn texel(tex: *const scene.Texture, s: f64, t: f64) Color {
    const fs = s - @floor(s);
    const ft = t - @floor(t);
    const wf: f64 = @floatFromInt(tex.w);
    const hf: f64 = @floatFromInt(tex.h);
    var x: u32 = tex.w - 1;
    const xs = fs * wf;
    if (xs < wf) x = @intFromFloat(xs);
    var y: u32 = tex.h - 1;
    const ys = ft * hf;
    if (ys < hf) y = @intFromFloat(ys);
    const row = tex.h - 1 - y;
    const k = (@as(usize, row) * tex.w + x) * 3;
    return c255(tex.data[k..][0..3].*);
}

inline fn quantize(x: f64) u8 {
    const y = if (x < 0.0) 0.0 else if (x > 1.0) 1.0 else x;
    return @intFromFloat(@floor(255.0 * y + 0.5));
}

pub const Result = struct {
    stats: Stats,
    /// Tiles rendered per worker (length = workers), owned by the caller.
    tiles: []u64,
};

/// Renders into `pixels` (width*height*3 bytes) with `set.workers` threads.
pub fn render(gpa: std.mem.Allocator, sc: *const scene.Scene, bvh: *const bvh_mod.Bvh, pixels: []u8, set: Settings) !Result {
    std.debug.assert(pixels.len == @as(usize, sc.width) * sc.height * 3);
    const geo = try bvh_mod.geometry(gpa, sc.prims);
    defer gpa.free(geo);
    const pmat = try gpa.alloc(u32, sc.prims.len);
    defer gpa.free(pmat);
    for (pmat, sc.prims) |*m, p| m.* = p.material;
    const mats = try gpa.alloc(RMat, sc.materials.len);
    defer gpa.free(mats);
    for (mats, sc.materials) |*r, *m| {
        r.* = .{ .m = m, .col = c255(m.color) };
    }
    const tiles_x = (sc.width + TILE - 1) / TILE;
    const tiles_y = (sc.height + TILE - 1) / TILE;
    var sh = Shared{
        .sc = sc,
        .bvh = bvh,
        .geo = geo,
        .pmat = pmat,
        .mats = mats,
        .bg = c255(sc.background),
        .cam = camera.Camera.init(sc),
        .set = set,
        .tiles_x = tiles_x,
        .ntiles = tiles_x * tiles_y,
        .pixels = pixels,
        .next = std.atomic.Value(u32).init(0),
    };
    const nw: usize = set.workers;
    const stack_len = bvh.stackSize();
    const stacks = try gpa.alloc(bvh_mod.StackEntry, stack_len * nw);
    defer gpa.free(stacks);
    const workers = try gpa.alloc(Worker, nw);
    defer gpa.free(workers);
    for (workers, 0..) |*w, i| w.* = .{ .sh = &sh, .stack = stacks[i * stack_len ..][0..stack_len] };
    const threads = try gpa.alloc(std.Thread, nw);
    defer gpa.free(threads);
    var spawned: usize = 0;
    defer for (threads[0..spawned]) |t| t.join();
    for (workers, threads) |*w, *t| {
        t.* = try std.Thread.spawn(.{ .stack_size = 4 * 1024 * 1024 }, Worker.run, .{w});
        spawned += 1;
    }
    for (threads) |t| t.join();
    spawned = 0;
    var res = Result{ .stats = .{}, .tiles = try gpa.alloc(u64, nw) };
    for (workers, res.tiles) |*w, *tl| {
        const s = &res.stats;
        s.ctr.nodes += w.st.ctr.nodes;
        s.ctr.boxes += w.st.ctr.boxes;
        s.ctr.prims += w.st.ctr.prims;
        s.primary += w.st.primary;
        s.shadow += w.st.shadow;
        s.secondary += w.st.secondary;
        s.tiles += w.st.tiles;
        tl.* = w.st.tiles;
    }
    return res;
}
