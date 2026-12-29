//! sort [-rnu] [-k FIELD] [-t SEP] [FILE]... (spec/small.md)
const std = @import("std");
const diag = @import("../lib/diag.zig");
const lines = @import("../lib/lines.zig");
const numconv = @import("../lib/numconv.zig");
const opts = @import("../lib/opts.zig");
const stream = @import("../lib/stream.zig");

/// The exact decimal value of a -n key: integer digits without leading
/// zeros, fraction digits without trailing zeros; zero is never negative.
const Num = struct {
    neg: bool,
    int: []const u8,
    frac: []const u8,

    fn parse(key: []const u8) Num {
        var i: usize = 0;
        while (i < key.len and isBlank(key[i])) i += 1;
        var neg = false;
        if (i < key.len and key[i] == '-') {
            neg = true;
            i += 1;
        }
        const int_start = i;
        while (i < key.len and std.ascii.isDigit(key[i])) i += 1;
        var int = key[int_start..i];
        var frac: []const u8 = "";
        if (i < key.len and key[i] == '.') {
            const f = i + 1;
            i = f;
            while (i < key.len and std.ascii.isDigit(key[i])) i += 1;
            frac = key[f..i];
        }
        while (int.len > 0 and int[0] == '0') int = int[1..];
        while (frac.len > 0 and frac[frac.len - 1] == '0') frac = frac[0 .. frac.len - 1];
        return .{ .neg = neg and (int.len > 0 or frac.len > 0), .int = int, .frac = frac };
    }

    fn order(a: Num, b: Num) std.math.Order {
        if (a.neg != b.neg) return if (a.neg) .lt else .gt;
        var m = std.math.order(a.int.len, b.int.len);
        if (m == .eq) m = std.mem.order(u8, a.int, b.int);
        if (m == .eq) m = std.mem.order(u8, a.frac, b.frac);
        return if (a.neg) m.invert() else m;
    }
};

const Item = struct {
    line: []const u8,
    key: []const u8,
    num: Num,
};

const Ctx = struct {
    numeric: bool,
    reverse: bool,

    fn keyOrder(c: Ctx, a: *const Item, b: *const Item) std.math.Order {
        return if (c.numeric) Num.order(a.num, b.num) else std.mem.order(u8, a.key, b.key);
    }

    fn lessThan(c: Ctx, a: Item, b: Item) bool {
        var o = c.keyOrder(&a, &b);
        if (o == .eq) o = std.mem.order(u8, a.line, b.line);
        return if (c.reverse) o == .gt else o == .lt;
    }
};

fn isBlank(b: u8) bool {
    return b == ' ' or b == '\t';
}

fn keyOf(line: []const u8, field: u64, sep: ?u8) []const u8 {
    if (field == 0) return line;
    var i: usize = 0;
    if (sep) |s| {
        var k: u64 = 1;
        while (k < field) : (k += 1) {
            i = (std.mem.indexOfScalarPos(u8, line, i, s) orelse return "") + 1;
        }
        return line[i..];
    }
    var k: u64 = 0;
    while (true) {
        while (i < line.len and isBlank(line[i])) i += 1;
        if (i >= line.len) return "";
        k += 1;
        if (k == field) return line[i..];
        while (i < line.len and !isBlank(line[i])) i += 1;
    }
}

pub fn main(args: []const []const u8) u8 {
    const gpa = diag.gpa;
    var o = opts.Parser.init(args);
    var ctx = Ctx{ .numeric = false, .reverse = false };
    var unique = false;
    var field_arg: ?[]const u8 = null;
    var sep_arg: ?[]const u8 = null;
    while (o.next("rnuk:t:") catch return 2) |c| switch (c) {
        'r' => ctx.reverse = true,
        'n' => ctx.numeric = true,
        'u' => unique = true,
        'k' => field_arg = o.arg,
        't' => sep_arg = o.arg,
        else => unreachable,
    };
    var field: u64 = 0;
    if (field_arg) |a| field = numconv.parsePositive(a) orelse return diag.usage("invalid number: ", a);
    var sep: ?u8 = null;
    if (sep_arg) |a| {
        if (a.len != 1) return diag.usage("invalid argument: ", a);
        sep = a[0];
    }
    const ops: []const []const u8 = if (o.operands().len > 0) o.operands() else &.{"-"};
    var items: std.ArrayList(Item) = .empty;
    var failed = false;
    for (ops) |op| {
        var data: std.ArrayList(u8) = .empty;
        stream.readOperand(op, &data) catch |e| {
            diag.fileError(op, e);
            failed = true;
            continue;
        };
        var it = lines.Splitter.init(data.items);
        while (it.next()) |l| {
            const line = lines.content(l);
            const key = keyOf(line, field, sep);
            items.append(gpa, .{ .line = line, .key = key, .num = if (ctx.numeric) Num.parse(key) else undefined }) catch diag.oom();
        }
    }
    if (failed) return 2;
    std.sort.pdq(Item, items.items, ctx, Ctx.lessThan);
    for (items.items, 0..) |*it, i| {
        if (unique and i > 0 and ctx.keyOrder(&items.items[i - 1], it) == .eq) continue;
        stream.write(it.line);
        stream.byte('\n');
    }
    return 0;
}
