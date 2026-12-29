//! Command-line parsing (spec/m1.md "Command line", spec/m2.md).

const std = @import("std");

pub const Command = enum { render, build, trace };
pub const Mode = enum { bvh, brute };

pub const Options = struct {
    cmd: Command,
    scene: []const u8,
    /// trace only.
    rays: []const u8 = "",
    out: []const u8,
    workers: u32 = 1,
    spp: u32 = 1,
    depth: u32 = 0,
    seed: u64 = 1,
    mode: Mode = .bvh,
    stats: bool = false,
    timings: bool = false,
};

/// Usage error with a message for `rayb: error: usage: <msg>`.
pub const Usage = struct {
    msg: []const u8 = "",
    arg: []const u8 = "",
};

/// ASCII decimal digits only, at most 20, then range-checked.
fn parseUint(s: []const u8, lo: u64, hi: u64) ?u64 {
    if (s.len == 0 or s.len > 20) return null;
    var v: u128 = 0;
    for (s) |c| {
        if (c < '0' or c > '9') return null;
        v = v * 10 + (c - '0');
    }
    if (v < lo or v > hi) return null;
    return @intCast(v);
}

const Opt = enum { out, workers, spp, depth, seed, mode, stats, timings };

fn lookup(cmd: Command, k: []const u8) ?Opt {
    const map = [_]struct { []const u8, Opt }{
        .{ "--out", .out },     .{ "--workers", .workers }, .{ "--spp", .spp },
        .{ "--depth", .depth }, .{ "--seed", .seed },       .{ "--mode", .mode },
        .{ "--stats", .stats }, .{ "--timings", .timings },
    };
    for (map) |e| if (std.mem.eql(u8, e[0], k)) {
        const ok = switch (e[1]) {
            .out, .stats, .timings => true,
            .workers, .spp, .depth, .seed => cmd == .render,
            .mode => cmd == .trace,
        };
        return if (ok) e[1] else null;
    };
    return null;
}

/// Parses argv[1..]. Returns null and fills `u` on a usage error.
pub fn parse(args: []const []const u8, u: *Usage) ?Options {
    if (args.len == 0) {
        u.* = .{ .msg = "rayb render|build|trace ..." };
        return null;
    }
    const cmd = std.meta.stringToEnum(Command, args[0]) orelse {
        u.* = .{ .msg = "unknown command", .arg = args[0] };
        return null;
    };
    const npos: usize = if (cmd == .trace) 2 else 1;
    const rest = args[1..];
    if (rest.len < npos) {
        u.* = .{ .msg = "missing path argument(s)" };
        return null;
    }
    for (rest[0..npos]) |p| if (std.mem.startsWith(u8, p, "--")) {
        u.* = .{ .msg = "missing path argument(s)" };
        return null;
    };
    var o = Options{ .cmd = cmd, .scene = rest[0], .out = "" };
    if (cmd == .trace) o.rays = rest[1];
    var seen: [std.enums.values(Opt).len]bool = @splat(false);
    var i: usize = npos;
    while (i < rest.len) {
        const k = rest[i];
        const opt = lookup(cmd, k) orelse {
            u.* = .{ .msg = "unknown option", .arg = k };
            return null;
        };
        if (seen[@backingInt(opt)]) {
            u.* = .{ .msg = "duplicate option", .arg = k };
            return null;
        }
        seen[@backingInt(opt)] = true;
        if (opt == .stats or opt == .timings) {
            if (opt == .stats) o.stats = true else o.timings = true;
            i += 1;
            continue;
        }
        if (i + 1 >= rest.len) {
            u.* = .{ .msg = "missing value for", .arg = k };
            return null;
        }
        const v = rest[i + 1];
        i += 2;
        const bad = Usage{ .msg = "bad value for", .arg = k };
        switch (opt) {
            .out => o.out = v,
            .workers => o.workers = @intCast(parseUint(v, 1, 64) orelse {
                u.* = bad;
                return null;
            }),
            .spp => o.spp = @intCast(parseUint(v, 1, 1024) orelse {
                u.* = bad;
                return null;
            }),
            .depth => o.depth = @intCast(parseUint(v, 0, 16) orelse {
                u.* = bad;
                return null;
            }),
            .seed => o.seed = parseUint(v, 0, std.math.maxInt(u64)) orelse {
                u.* = bad;
                return null;
            },
            .mode => o.mode = std.meta.stringToEnum(Mode, v) orelse {
                u.* = bad;
                return null;
            },
            .stats, .timings => unreachable,
        }
    }
    if (!seen[@backingInt(Opt.out)]) {
        u.* = .{ .msg = "--out is required" };
        return null;
    }
    return o;
}
