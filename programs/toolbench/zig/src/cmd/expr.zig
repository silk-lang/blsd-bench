//! expr EXPRESSION (spec/standard.md): parse all tokens, then evaluate.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const stream = @import("../lib/stream.zig");

/// A parsed expression: a literal token or a binary operation on two nodes.
const Node = union(enum) {
    lit: []const u8,
    op: struct { op: []const u8, l: *const Node, r: *const Node },
};

const levels = [_][]const []const u8{
    &.{"|"},
    &.{"&"},
    &.{ "=", "!=", "<", "<=", ">", ">=" },
    &.{ "+", "-" },
    &.{ "*", "/", "%" },
};

const Fail = error{Fail};

fn fail(msg: []const u8) Fail {
    diag.say(msg);
    return error.Fail;
}

const Parser = struct {
    toks: []const []const u8,
    pos: usize = 0,

    fn peekIn(p: *Parser, set: []const []const u8) bool {
        if (p.pos >= p.toks.len) return false;
        for (set) |s| if (std.mem.eql(u8, p.toks[p.pos], s)) return true;
        return false;
    }

    fn parse(p: *Parser, level: usize) Fail!*const Node {
        const gpa = diag.gpa;
        if (level == levels.len) {
            if (p.pos >= p.toks.len) return fail("syntax error");
            const t = p.toks[p.pos];
            p.pos += 1;
            if (std.mem.eql(u8, t, ")")) return fail("syntax error");
            if (std.mem.eql(u8, t, "(")) {
                const inner = try p.parse(0);
                if (p.pos >= p.toks.len or !std.mem.eql(u8, p.toks[p.pos], ")")) return fail("syntax error");
                p.pos += 1;
                return inner;
            }
            const n = gpa.create(Node) catch diag.oom();
            n.* = .{ .lit = t };
            return n;
        }
        var node = try p.parse(level + 1);
        while (p.peekIn(levels[level])) {
            const op = p.toks[p.pos];
            p.pos += 1;
            const r = try p.parse(level + 1);
            const n = gpa.create(Node) catch diag.oom();
            n.* = .{ .op = .{ .op = op, .l = node, .r = r } };
            node = n;
        }
        return node;
    }
};

fn isNull(v: []const u8) bool {
    return v.len == 0 or (numconv.parseInt(v) orelse 1) == 0;
}

fn num(v: []const u8) Fail!i64 {
    return numconv.parseInt(v) orelse fail("non-integer argument");
}

fn eval(node: *const Node) Fail![]const u8 {
    const n = switch (node.*) {
        .lit => |t| return t,
        .op => |n| n,
    };
    const a = try eval(n.l);
    const b = try eval(n.r);
    const op = n.op;
    switch (op[0]) {
        '|' => return if (!isNull(a)) a else if (!isNull(b)) b else "0",
        '&' => return if (!isNull(a) and !isNull(b)) a else "0",
        '=', '!', '<', '>' => {
            const ord = if (numconv.parseInt(a)) |x| (if (numconv.parseInt(b)) |y| std.math.order(x, y) else null) else null;
            const r = ord orelse std.mem.order(u8, a, b);
            const t = switch (op[0]) {
                '=' => r == .eq,
                '!' => r != .eq,
                '<' => if (op.len == 1) r == .lt else r != .gt,
                else => if (op.len == 1) r == .gt else r != .lt,
            };
            return if (t) "1" else "0";
        },
        else => {},
    }
    const x: i128 = try num(a);
    const y: i128 = try num(b);
    if ((op[0] == '/' or op[0] == '%') and y == 0) return fail("division by zero");
    const v: i128 = switch (op[0]) {
        '+' => x + y,
        '-' => x - y,
        '*' => x * y,
        '/' => @divTrunc(x, y),
        else => @rem(x, y),
    };
    if (v < std.math.minInt(i64) or v > std.math.maxInt(i64)) return fail("integer overflow");
    const buf = diag.gpa.alloc(u8, 21) catch diag.oom();
    return numconv.formatI64(@intCast(v), buf[0..21]);
}

pub fn main(args: []const []const u8) u8 {
    var p = Parser{ .toks = args[1..] };
    const tree = p.parse(0) catch return 2;
    if (p.pos != p.toks.len) {
        _ = fail("syntax error") catch {};
        return 2;
    }
    const res = eval(tree) catch return 2;
    stream.write(res);
    stream.byte('\n');
    return if (isNull(res)) 1 else 0;
}
