//! Thin `siteb` CLI (spec/m1.md section 1).

const std = @import("std");
const Io = std.Io;
const siteb = @import("siteb");

fn fail(io: Io, line: []const u8, code: u8) noreturn {
    Io.File.stderr().writeStreamingAll(io, line) catch {};
    std.process.exit(code);
}

fn usage(io: Io) noreturn {
    fail(io, "error usage - 0\n", 2);
}

/// Parses `build SRC` followed by options in any order, each exactly once.
fn parseArgs(args: []const [:0]const u8) ?siteb.site.Options {
    if (args.len < 2 or !std.mem.eql(u8, args[0], "build") or args[1].len == 0) return null;
    var out: ?[]const u8 = null;
    var cache: ?[]const u8 = null;
    var mode: ?[]const u8 = null;
    var stats: ?[]const u8 = null;
    var i: usize = 2;
    while (i < args.len) : (i += 2) {
        const k = args[i];
        if (i + 1 >= args.len or args[i + 1].len == 0) return null;
        const slot: *?[]const u8 = if (std.mem.eql(u8, k, "--out"))
            &out
        else if (std.mem.eql(u8, k, "--cache"))
            &cache
        else if (std.mem.eql(u8, k, "--mode"))
            &mode
        else if (std.mem.eql(u8, k, "--stats"))
            &stats
        else
            return null;
        if (slot.* != null) return null;
        slot.* = args[i + 1];
    }
    const m = std.meta.stringToEnum(siteb.site.Mode, mode orelse "full") orelse return null;
    return .{ .src = args[1], .out = out orelse return null, .cache = cache orelse return null, .mode = m, .stats = stats };
}

pub fn main(init: std.process.Init) !void {
    const io = init.io;
    const all = try init.minimal.args.toSlice(init.arena.allocator());
    const opts = parseArgs(all[1..]) orelse usage(io);

    var arena = std.heap.ArenaAllocator.init(init.gpa);
    defer arena.deinit();
    var d: siteb.Diag = .{};
    _ = siteb.site.build(arena.allocator(), io, opts, &d) catch |e| switch (e) {
        error.Failed => {
            const line = d.line(arena.allocator()) catch fail(io, "error io - 0\n", 1);
            fail(io, line, 1);
        },
        error.OutOfMemory => fail(io, "error io - 0\n", 1),
    };
}
