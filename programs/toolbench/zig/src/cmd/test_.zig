//! test EXPRESSION (spec/standard.md): POSIX evaluation by argument count.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const fsx = @import("../lib/fsx.zig");
const numconv = @import("../lib/numconv.zig");

const unary_ops = [_][]const u8{ "-e", "-f", "-d", "-h", "-L", "-p", "-s", "-n", "-z" };
const binary_ops = [_][]const u8{ "=", "!=", "-eq", "-ne", "-lt", "-le", "-gt", "-ge" };

fn isOneOf(s: []const u8, set: []const []const u8) bool {
    for (set) |x| if (std.mem.eql(u8, s, x)) return true;
    return false;
}

fn unary(op: []const u8, x: []const u8) bool {
    switch (op[1]) {
        'n' => return x.len > 0,
        'z' => return x.len == 0,
        'h', 'L' => return (fsx.lstat(x) catch return false).isLink(),
        else => {},
    }
    const s = fsx.stat(x) catch return false;
    return switch (op[1]) {
        'e' => true,
        'f' => s.isReg(),
        'd' => s.isDir(),
        'p' => s.isFifo(),
        else => s.size > 0,
    };
}

fn int(s: []const u8) error{Usage}!i64 {
    return numconv.parseInt(s) orelse {
        _ = diag.usage("invalid number: ", s);
        return error.Usage;
    };
}

fn binary(x: []const u8, op: []const u8, y: []const u8) error{Usage}!bool {
    if (op[0] == '=') return std.mem.eql(u8, x, y);
    if (op[0] == '!') return !std.mem.eql(u8, x, y);
    const a = try int(x);
    const b = try int(y);
    const r = std.math.order(a, b);
    const ops = [_]struct { []const u8, bool }{
        .{ "-eq", r == .eq }, .{ "-ne", r != .eq }, .{ "-lt", r == .lt },
        .{ "-le", r != .gt }, .{ "-gt", r == .gt }, .{ "-ge", r != .lt },
    };
    for (ops) |e| if (std.mem.eql(u8, op, e[0])) return e[1];
    unreachable;
}

fn bad(what: []const u8, arg: []const u8) error{Usage} {
    _ = diag.usage(what, arg);
    return error.Usage;
}

fn eval(a: []const []const u8) error{Usage}!bool {
    const eq = std.mem.eql;
    switch (a.len) {
        0 => return false,
        1 => return a[0].len > 0,
        2 => {
            if (eq(u8, a[0], "!")) return !try eval(a[1..]);
            if (isOneOf(a[0], &unary_ops)) return unary(a[0], a[1]);
            return bad("invalid argument: ", a[0]);
        },
        3 => {
            if (isOneOf(a[1], &binary_ops)) return binary(a[0], a[1], a[2]);
            if (eq(u8, a[0], "!")) return !try eval(a[1..]);
            if (eq(u8, a[0], "(") and eq(u8, a[2], ")")) return eval(a[1..2]);
            return bad("invalid argument: ", a[1]);
        },
        4 => {
            if (eq(u8, a[0], "!")) return !try eval(a[1..]);
            if (eq(u8, a[0], "(") and eq(u8, a[3], ")")) return eval(a[1..3]);
            return bad("invalid argument: ", a[0]);
        },
        else => return bad("extra operand: ", a[4]),
    }
}

pub fn main(args: []const []const u8) u8 {
    const r = eval(args[1..]) catch return 2;
    return if (r) 0 else 1;
}
