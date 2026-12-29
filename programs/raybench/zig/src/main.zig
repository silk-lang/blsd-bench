//! rayb entry point (spec/m1.md, spec/m2.md). Exit codes: 0 success,
//! 2 usage, 3 parse, 4 io; one `rayb: error: <category>: ...` line on stderr.

const std = @import("std");
const Io = std.Io;
const cli = @import("cli.zig");
const scene = @import("scene.zig");
const render = @import("render.zig");
const ppm = @import("ppm.zig");
const bvh_mod = @import("bvh.zig");
const rays_mod = @import("rays.zig");

const EXIT_USAGE: u8 = 2;
const EXIT_PARSE: u8 = 3;
const EXIT_IO: u8 = 4;

fn die(io: Io, gpa: std.mem.Allocator, code: u8, comptime fmt: []const u8, args: anytype) noreturn {
    const line = std.fmt.allocPrint(gpa, "rayb: error: " ++ fmt ++ "\n", args) catch "rayb: error: out of memory\n";
    Io.File.stderr().writeStreamingAll(io, line) catch {};
    std.process.exit(code);
}

fn writeStats(io: Io, gpa: std.mem.Allocator, comptime fmt: []const u8, args: anytype) void {
    const line = std.fmt.allocPrint(gpa, "stats " ++ fmt ++ "\n", args) catch return;
    Io.File.stderr().writeStreamingAll(io, line) catch {};
}

fn writeOut(io: Io, arena: std.mem.Allocator, path: []const u8, bytes: []const u8) void {
    Io.Dir.cwd().writeFile(io, .{ .sub_path = path, .data = bytes }) catch
        die(io, arena, EXIT_IO, "io: {s}: cannot write", .{path});
}

/// Stage times for `--timings` (spec/m4.md), from the monotonic clock.
const Timer = struct {
    io: Io,
    t: Io.Timestamp,
    /// parse, build, work, write (nanoseconds).
    ns: [4]i96 = @splat(0),

    const Stage = enum { parse, build, work, write };

    fn start(io: Io) Timer {
        return .{ .io = io, .t = Io.Timestamp.now(io, .awake) };
    }

    fn lap(self: *Timer, stage: Stage) void {
        const now = Io.Timestamp.now(self.io, .awake);
        self.ns[@backingInt(stage)] += self.t.durationTo(now).toNanoseconds();
        self.t = now;
    }

    fn ms(self: *const Timer, stage: Stage) f64 {
        return @as(f64, @floatFromInt(self.ns[@backingInt(stage)])) / 1e6;
    }

    fn write(self: *const Timer, gpa: std.mem.Allocator) void {
        const line = std.fmt.allocPrint(gpa, "timings parse_ms={d:.3} build_ms={d:.3} work_ms={d:.3} write_ms={d:.3}\n", .{
            self.ms(.parse), self.ms(.build), self.ms(.work), self.ms(.write),
        }) catch return;
        Io.File.stderr().writeStreamingAll(self.io, line) catch {};
    }
};

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    var tm = Timer.start(io);
    const gpa = init.gpa;
    const arena = init.arena.allocator();
    const argv = try init.minimal.args.toSlice(arena);
    const args = try arena.alloc([]const u8, argv.len -| 1);
    for (args, 0..) |*a, i| a.* = argv[i + 1];

    // 1. Command line.
    var u: cli.Usage = .{};
    const opts = cli.parse(args, &u) orelse {
        if (u.arg.len > 0)
            die(io, arena, EXIT_USAGE, "usage: {s} {s}", .{ u.msg, u.arg })
        else
            die(io, arena, EXIT_USAGE, "usage: {s}", .{u.msg});
    };

    // 2. Reading the scene. Files over 64 MiB are a parse error at line 0.
    var too_large = false;
    const data: []u8 = Io.Dir.cwd().readFileAlloc(io, opts.scene, gpa, .limited(scene.MAX_FILE + 1)) catch |e| switch (e) {
        error.StreamTooLong => blk: {
            too_large = true;
            break :blk &.{};
        },
        error.OutOfMemory => die(io, arena, EXIT_IO, "io: {s}: out of memory", .{opts.scene}),
        else => die(io, arena, EXIT_IO, "io: {s}: cannot read", .{opts.scene}),
    };
    if (too_large) die(io, arena, EXIT_PARSE, "parse: {s}:0: file too large", .{opts.scene});

    // 3. Parsing, including meshes.
    var diag: scene.Diag = .{};
    var sc = scene.parse(gpa, io, opts.scene, data, &diag) catch |e| switch (e) {
        error.Parse => die(io, arena, EXIT_PARSE, "parse: {s}:{d}: {s}", .{ diag.path, diag.line, diag.msg }),
        error.Io => die(io, arena, EXIT_IO, "io: {s}: cannot read", .{diag.path}),
        error.OutOfMemory => die(io, arena, EXIT_IO, "io: {s}: out of memory", .{opts.scene}),
    };
    gpa.free(data);
    defer sc.deinit(gpa);

    switch (opts.cmd) {
        .render => {
            tm.lap(.parse);
            var bvh = try bvh_mod.build(gpa, sc.prims);
            defer bvh.deinit(gpa);
            tm.lap(.build);
            const img = try ppm.alloc(gpa, sc.width, sc.height);
            defer img.deinit(gpa);
            const res = try render.render(gpa, &sc, &bvh, img.pixels(), .{
                .spp = opts.spp,
                .depth = opts.depth,
                .seed = opts.seed,
                .workers = opts.workers,
            });
            defer gpa.free(res.tiles);
            tm.lap(.work);
            writeOut(io, arena, opts.out, img.bytes);
            tm.lap(.write);
            if (opts.stats) {
                const st = res.stats;
                writeStats(io, arena, "rays={d} shadow={d} secondary={d} nodes={d} boxes={d} prims={d}", .{
                    st.primary, st.shadow, st.secondary, st.ctr.nodes, st.ctr.boxes, st.ctr.prims,
                });
                var line: std.ArrayList(u8) = .empty;
                line.print(arena, "workers {d} tiles", .{res.tiles.len}) catch {};
                for (res.tiles) |t| line.print(arena, " {d}", .{t}) catch {};
                line.append(arena, '\n') catch {};
                Io.File.stderr().writeStreamingAll(io, line.items) catch {};
            }
        },
        .build => {
            tm.lap(.parse);
            var bvh = try bvh_mod.build(gpa, sc.prims);
            defer bvh.deinit(gpa);
            tm.lap(.build);
            var buf: [256]u8 = undefined;
            const summary = bvh.summary(&buf, sc.prims.len);
            tm.lap(.work);
            writeOut(io, arena, opts.out, summary);
            tm.lap(.write);
            if (opts.stats) writeStats(io, arena, "primitives={d} nodes={d}", .{ sc.prims.len, bvh.nodes.len });
        },
        .trace => {
            // 4. Read and validate RAYS.
            const rdata = Io.Dir.cwd().readFileAlloc(io, opts.rays, gpa, .unlimited) catch |e| switch (e) {
                error.OutOfMemory => die(io, arena, EXIT_IO, "io: {s}: out of memory", .{opts.rays}),
                else => die(io, arena, EXIT_IO, "io: {s}: cannot read", .{opts.rays}),
            };
            defer gpa.free(rdata);
            var msg: []const u8 = "";
            const rays = rays_mod.parse(rdata, &msg) orelse
                die(io, arena, EXIT_PARSE, "parse: {s}:0: {s}", .{ opts.rays, msg });
            tm.lap(.parse);
            // 5. Compute.
            const hits = try rays_mod.allocHits(gpa, rays.count);
            defer gpa.free(hits);
            var ctr: bvh_mod.Counters = .{};
            var nhits: u64 = 0;
            switch (opts.mode) {
                .bvh => {
                    var bvh = try bvh_mod.build(gpa, sc.prims);
                    defer bvh.deinit(gpa);
                    const stack = try gpa.alloc(bvh_mod.StackEntry, bvh.stackSize());
                    defer gpa.free(stack);
                    tm.lap(.build);
                    for (0..rays.count) |i| {
                        const r = rays.get(i);
                        const h = bvh.closest(r.o, r.d, &ctr, stack);
                        if (h.id >= 0) nhits += 1;
                        rays_mod.putHit(hits, i, h.id, h.t);
                    }
                },
                .brute => {
                    const geo = try bvh_mod.geometry(gpa, sc.prims);
                    defer gpa.free(geo);
                    for (0..rays.count) |i| {
                        const r = rays.get(i);
                        const h = bvh_mod.closestBrute(geo, r.o, r.d, &ctr);
                        if (h.id >= 0) nhits += 1;
                        rays_mod.putHit(hits, i, h.id, h.t);
                    }
                },
            }
            tm.lap(.work);
            // 6. Write.
            writeOut(io, arena, opts.out, hits);
            tm.lap(.write);
            if (opts.stats) writeStats(io, arena, "rays={d} hits={d} nodes={d} boxes={d} prims={d}", .{
                rays.count, nhits, ctr.nodes, ctr.boxes, ctr.prims,
            });
        },
    }
    if (opts.timings) tm.write(arena);
}
