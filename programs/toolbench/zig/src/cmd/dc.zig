//! dc [FILE]... (spec/full.md section 6): a stack calculator on signed
//! 64-bit integers.
const std = @import("std");
const diag = @import("../lib/diag.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// The inputs as one byte stream; each operand is read when reached.
const Source = struct {
    ops: []const []const u8,
    next_op: usize = 0,
    buf: std.ArrayList(u8) = .empty,
    pos: usize = 0,
    failed: bool = false,

    fn fill(s: *Source) bool {
        while (s.pos >= s.buf.items.len) {
            if (s.next_op >= s.ops.len) return false;
            const op = s.ops[s.next_op];
            s.next_op += 1;
            s.buf.clearRetainingCapacity();
            s.pos = 0;
            stream.readOperand(op, &s.buf) catch |e| {
                diag.fileError(op, e);
                s.failed = true;
                s.buf.clearRetainingCapacity();
            };
        }
        return true;
    }

    fn peek(s: *Source) ?u8 {
        return if (s.fill()) s.buf.items[s.pos] else null;
    }

    fn next(s: *Source) ?u8 {
        const c = s.peek() orelse return null;
        s.pos += 1;
        return c;
    }
};

var errors = false;

fn err(msg: []const u8) void {
    diag.say(msg);
    errors = true;
}

fn writeI64(v: i64) void {
    var b: [21]u8 = undefined;
    stream.write(numconv.formatI64(v, &b));
}

fn power(a: i64, b: i64) ?i64 {
    if (a == 0 or a == 1) return if (b == 0) 1 else a;
    if (a == -1) return if (@mod(b, 2) == 0) 1 else -1;
    if (b > 64) return null;
    var r: i64 = 1;
    var k: i64 = 0;
    while (k < b) : (k += 1) r = std.math.mul(i64, r, a) catch return null;
    return r;
}

fn tdiv(a: i64, b: i64) ?i64 {
    if (a == std.math.minInt(i64) and b == -1) return null;
    return @divTrunc(a, b);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    if (o.next("") catch return 2) |_| unreachable;
    const gpa = diag.gpa;
    var src = Source{ .ops = if (o.operands().len > 0) o.operands() else &.{"-"} };
    defer src.buf.deinit(gpa);
    var stack: std.ArrayList(i64) = .empty;
    defer stack.deinit(gpa);
    var regs: [256]i64 = @splat(0);
    while (src.next()) |c| {
        switch (c) {
            ' ', '\t', '\n' => {},
            '0'...'9', '_' => {
                const neg = c == '_';
                var v: u128 = if (neg) 0 else c - '0';
                var any = !neg;
                while (src.peek()) |d| {
                    if (d < '0' or d > '9') break;
                    _ = src.next();
                    any = true;
                    v = @min(v * 10 + (d - '0'), 1 << 100);
                }
                if (!any) {
                    err("unknown command: _");
                    continue;
                }
                const limit: u128 = if (neg) 1 << 63 else (1 << 63) - 1;
                if (v > limit) {
                    err("integer overflow");
                    continue;
                }
                const sv: i128 = @intCast(v);
                stack.append(gpa, @intCast(if (neg) -sv else sv)) catch diag.oom();
            },
            '+', '-', '*', '/', '%', '^' => {
                const n = stack.items.len;
                if (n < 2) {
                    err("stack empty");
                    continue;
                }
                const a = stack.items[n - 2];
                const b = stack.items[n - 1];
                if ((c == '/' or c == '%') and b == 0) {
                    err("division by zero");
                    continue;
                }
                if (c == '^' and b < 0) {
                    err("negative exponent");
                    continue;
                }
                const r: ?i64 = switch (c) {
                    '+' => std.math.add(i64, a, b) catch null,
                    '-' => std.math.sub(i64, a, b) catch null,
                    '*' => std.math.mul(i64, a, b) catch null,
                    '/' => tdiv(a, b),
                    '%' => if (b == -1) 0 else @rem(a, b),
                    else => power(a, b),
                };
                const v = r orelse {
                    err("integer overflow");
                    continue;
                };
                stack.items.len = n - 1;
                stack.items[n - 2] = v;
            },
            'v' => {
                const n = stack.items.len;
                if (n == 0) {
                    err("stack empty");
                } else if (stack.items[n - 1] < 0) {
                    err("square root of negative number");
                } else {
                    stack.items[n - 1] = @intCast(std.math.sqrt(@as(u64, @intCast(stack.items[n - 1]))));
                }
            },
            'p', 'n', 'd' => {
                const n = stack.items.len;
                if (n == 0) {
                    err("stack empty");
                    continue;
                }
                const top = stack.items[n - 1];
                switch (c) {
                    'p' => {
                        writeI64(top);
                        stream.byte('\n');
                    },
                    'n' => {
                        writeI64(top);
                        stack.items.len = n - 1;
                    },
                    else => stack.append(gpa, top) catch diag.oom(),
                }
            },
            'f' => {
                var i = stack.items.len;
                while (i > 0) {
                    i -= 1;
                    writeI64(stack.items[i]);
                    stream.byte('\n');
                }
            },
            'c' => stack.clearRetainingCapacity(),
            'r' => {
                const n = stack.items.len;
                if (n < 2) {
                    err("stack empty");
                } else {
                    std.mem.swap(i64, &stack.items[n - 2], &stack.items[n - 1]);
                }
            },
            'z' => stack.append(gpa, @intCast(stack.items.len)) catch diag.oom(),
            's', 'l' => {
                const r = src.next() orelse {
                    err(if (c == 's') "unknown command: s" else "unknown command: l");
                    break;
                };
                if (c == 'l') {
                    stack.append(gpa, regs[r]) catch diag.oom();
                } else if (stack.pop()) |v| {
                    regs[r] = v;
                } else err("stack empty");
            },
            'q' => break,
            else => {
                diag.sayParts(&.{ "unknown command: ", &.{c} });
                errors = true;
            },
        }
    }
    return if (errors or src.failed) 2 else 0;
}
