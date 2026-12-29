//! numfmt [-f UNIT] [-t UNIT] [NUMBER]... (spec/full.md section 6).
//! Values are exact fractions num / den (den a power of ten).
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

const Big = u256;

const Unit = struct { base: Big, suffixes: [6][]const u8 };

const units = [_]struct { []const u8, ?Unit }{
    .{ "none", null },
    .{ "si", .{ .base = 1000, .suffixes = .{ "K", "M", "G", "T", "P", "E" } } },
    .{ "iec", .{ .base = 1024, .suffixes = .{ "K", "M", "G", "T", "P", "E" } } },
    .{ "iec-i", .{ .base = 1024, .suffixes = .{ "Ki", "Mi", "Gi", "Ti", "Pi", "Ei" } } },
};

fn lookup(name: []const u8) ?*const ?Unit {
    for (&units) |*u| if (std.mem.eql(u8, u[0], name)) return &u[1];
    return null;
}

const Value = struct { neg: bool, num: Big, den: Big };

fn isDigit(c: u8) bool {
    return c >= '0' and c <= '9';
}

fn parse(w: []const u8, unit: ?Unit) ?Value {
    var i: usize = 0;
    const neg = w.len > 0 and w[0] == '-';
    if (neg) i = 1;
    const int_start = i;
    while (i < w.len and isDigit(w[i])) i += 1;
    const int_digits = w[int_start..i];
    if (int_digits.len < 1 or int_digits.len > 18) return null;
    var num: Big = numconv.parseCount(int_digits).?;
    var den: Big = 1;
    if (i < w.len and w[i] == '.') {
        const fs = i + 1;
        var j = fs;
        while (j < w.len and isDigit(w[j])) j += 1;
        if (j == fs or j - fs > 9) return null;
        for (w[fs..j]) |c| {
            num = num * 10 + (c - '0');
            den *= 10;
        }
        i = j;
    }
    const suf = w[i..];
    for (suf) |c| if (!std.ascii.isAlphabetic(c)) return null;
    if (suf.len > 0) {
        const u = unit orelse return null;
        for (u.suffixes, 1..) |s, p| {
            if (std.mem.eql(u8, s, suf)) {
                num *= std.math.pow(Big, u.base, p);
                break;
            }
        } else return null;
    }
    return .{ .neg = neg, .num = num, .den = den };
}

fn ceilDiv(a: Big, b: Big) Big {
    return (a + b - 1) / b;
}

fn writeBig(v: Big) void {
    var buf: [80]u8 = undefined;
    var i: usize = buf.len;
    var x = v;
    while (true) {
        i -= 1;
        buf[i] = '0' + @as(u8, @intCast(x % 10));
        x /= 10;
        if (x == 0) break;
    }
    stream.write(buf[i..]);
}

fn format(v: Value, unit: ?Unit) void {
    if (v.neg and v.num != 0) stream.byte('-');
    const u = unit orelse return writeBig(ceilDiv(v.num, v.den));
    if (v.num < u.base * v.den) return writeBig(ceilDiv(v.num, v.den));
    var p: usize = 1;
    while (p < 6 and v.num >= std.math.pow(Big, u.base, p + 1) * v.den) p += 1;
    const qden = v.den * std.math.pow(Big, u.base, p);
    if (v.num < 10 * qden) {
        const t = ceilDiv(v.num * 10, qden);
        if (t >= 100) {
            stream.write("10");
        } else {
            writeBig(t / 10);
            stream.byte('.');
            writeBig(t % 10);
        }
    } else {
        const c = ceilDiv(v.num, qden);
        if (c >= u.base and p < 6) {
            p += 1;
            stream.write("1.0");
        } else writeBig(c);
    }
    stream.write(u.suffixes[p - 1]);
}

pub fn main(args: []const []const u8) u8 {
    var o = opts.Parser.init(args);
    var from: []const u8 = "none";
    var to: []const u8 = "none";
    while (o.next("f:t:") catch return 2) |c| switch (c) {
        'f' => from = o.arg,
        't' => to = o.arg,
        else => unreachable,
    };
    const fu = (lookup(from) orelse return diag.usage("invalid argument: ", from)).*;
    const tu = (lookup(to) orelse return diag.usage("invalid argument: ", to)).*;
    var input: std.ArrayList(u8) = .empty;
    defer input.deinit(diag.gpa);
    var words: std.ArrayList([]const u8) = .empty;
    defer words.deinit(diag.gpa);
    if (o.operands().len > 0) {
        words.appendSlice(diag.gpa, o.operands()) catch diag.oom();
    } else {
        stream.readOperand("-", &input) catch |e| {
            diag.fileError("-", e);
            return 2;
        };
        var it = lines.Splitter.init(input.items);
        while (it.next()) |raw| words.append(diag.gpa, lines.content(raw)) catch diag.oom();
    }
    for (words.items) |w| {
        const v = parse(w, fu) orelse return diag.usage("invalid number: ", w);
        format(v, tu);
        stream.byte('\n');
    }
    return 0;
}
